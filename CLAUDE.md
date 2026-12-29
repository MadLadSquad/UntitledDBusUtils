# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

UntitledDBusUtils is a standalone C++20 RAII/metaprogramming wrapper over the low-level `libdbus-1` C API. It has its own GitHub repo (`MadLadSquad/UntitledDBusUtils`) and is *also* vendored as a git submodule of UntitledImGuiFramework under `Framework/Modules/OS/ThirdParty/`. Treat it as an independent library: it does not depend on the framework, and changes here should make sense for standalone consumers.

Everything lives in the `UDBus` namespace. End-user API docs are on the [wiki](https://github.com/MadLadSquad/UntitledDBusUtils/wiki/) — consult it for usage examples rather than inferring API contracts from callers.

The header comment at the top of `DBusUtils.hpp` sets the tone: this is deliberately template-heavy code written to bend the C++ type system around dbus-1's dynamic type model. Expect that.

## Build

Only dependency is `dbus-1` (found via `pkg_check_modules`). No test suite exists — CI (`.github/workflows/CI.yaml`) only builds on Linux.

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=RELEASE
make -j"$(nproc)"
```

- `BUILD_VARIANT_STATIC` (CMake var) switches the library between `SHARED` (default) and `STATIC`. When consumed by the framework, this is driven by the framework's static/shared build mode.
- `UIMGUI_INSTALL` gates the `install()` rules (headers → `include/UntitledDBusUtils`, lib → `lib64/`, pkg-config → `lib/pkgconfig/`).
- The target unconditionally defines `UIMGUI_DBUS_SUBMODULE_ENABLED` for consumers.

## Architecture

The library splits cleanly into **RAII handle wrappers** and a **compile-time type-schema system** for (de)serialisation.

### RAII handle wrappers (thin, one class per dbus-1 object)
Each wraps a `DBus*` pointer, adds destructors, null-pointer guards, and `operator DBusFoo*()` conversions so instances pass straight into raw dbus-1 calls. Member functions mirror the C functions with the `dbus_<class>_` prefix stripped.
- `Error` (`Error.cpp`) — wraps `DBusError`.
- `Connection` (`Connection.cpp`) — bus/private connections, send / send_with_reply(_and_block).
- `Message` (`Message.cpp`, plus `MessageGet.cpp`) — wraps `DBusMessage*`; also the entry point for reading replies.
- `PendingCall` (`PendingCall.cpp`) — async reply handle.
- `Iterator` (`Iterator.cpp`) — thin wrapper over `DBusMessageIter` for users who want manual low-level control.

Naming conventions to preserve when adding methods: a `_raw` or `_1` suffix means "same operation but takes a raw dbus-1 type instead of our wrapper" (works around C++ overload rules). `_s` suffix denotes a `static` factory variant (e.g. `new_method_return_s`). Use `getMessagePointer()` when you need a `DBusMessage**` out-param — the `UDBUS_GET_MESSAGE(x)` macro that used to wrap it has been removed.

### Appending (serialisation) — `MessageBuilder` (`MessageAppend.cpp`)
Fluent `operator<<` / `.append()` API. Two-phase and **deferred**:
1. Streaming values and `MessageManipulators` enum tokens (`BeginStruct`/`EndStruct`, `BeginVariant`/`EndVariant`, `BeginArray`/`Next`/`EndArray`, `BeginDictEntry`/`EndDictEntry`) builds an in-memory tree of `AppendNode`s, each holding a deferred `event` lambda plus signature fragments. Nothing touches dbus-1 yet.
2. Streaming `EndMessage` walks the tree once, through `sendMessage`, firing each node's `event` to append into the live `DBusMessageIter` stack held on the `Message`, and then drops the tree. The message's own signature is never composed here — dbus-1 derives it from the appends themselves.

`getSignature` is not part of that walk. `composeContained` calls it earlier, at `EndArray`/`EndVariant`, only to compose the *contained* signature the container hands to `dbus_message_iter_open_container`; the result is parked in that node's `innerSignature` until its `event` runs. Two rules keep it correct, and both are easy to undo by accident:

- **Exactly one complete type, taken from the first field.** dbus-1 reads no further than that. Composing it from every element used to open a three-element array with `"iii"`, which truncation hid — until the concatenation was itself one complete type (`a(ai)` opening as `a(aii)`) and the append aborted mid-message.
- **An array or a variant contributes only its own type, never a second walk of its children.** Their contained signature is already in `innerSignature`. Structs and dict entries are the only containers `getSignature` recurses into, because theirs really is the concatenation of every field.

An array is validated as the whole array type (`"a"` + contained), not the contained part alone: `"{sv}"` is a complete type only as an array element, so `dbus_signature_validate_single` rejects it on its own but accepts `"a{sv}"`. That check is also where the 255-byte signature cap is caught.

`Next` is a no-op separator kept for readability. It used to clear `innerSignature`, which never did anything, since `EndArray` fills that field afterwards.

**Validation.** dbus-1 cannot report a malformed container back to us — `dbus_message_iter_open_container` asserts on a bad contained signature and reads a negative length out of an empty one — so the builder checks the stream itself and records the first failure in `MessageAppendResult`, readable through `getResult()`. `EndMessage` drops a message that failed rather than sending it, and leaves the result set (sticky until `reset()`/`setMessage()`) so there is something to read afterwards. Rejected: an empty array, struct, variant or dict entry; a variant holding other than one field or a dict entry other than two; a dict entry outside an array; an `End*` closing a different container than it opened; an unclosed container at `EndMessage`. A stray `End*` with nothing open stays silently ignored — it produces a correct message. A genuinely empty array is sent with `appendEmptyArray("{sv}")`, which takes the element type directly, since there is no first element to derive it from.

Every append is deferred, including one made at the root with no container open — running those eagerly would let a value streamed after a closed container overtake it in the message. Because an event does not run until `EndMessage`, **nothing streamed may be referenced by address**: each event owns a copy of its value and only forms the pointer dbus wants once it runs. Basics ride in a `std::uint64_t` (every basic dbus type fits, and its alignment satisfies `DBusBasicValue`), strings in a `std::string`, arrays of basics in a `std::vector<char>`. The one exception is `std::vector<const char*>`, which is borrowed rather than copied: both the table and the strings it points at must outlive `EndMessage`. Don't "optimise" a copy back into a borrow without understanding the lifetime reason documented inline.

### Getting (deserialisation) — `Message::handleMessage` + the `Type`/`Struct` tree (`DBusUtilsStructs.hpp`, `MessageGet.cpp`)
The user describes the expected reply shape as a compile-time linked list of references: `Type<A, B, C>` (nesting `Struct<...>`, `std::vector`, `std::map`, `Variant`, etc.). `handleMessage` walks an iterator stack in lockstep with this type tree; `routeType` (in `DBusUtils.hpp`) dispatches each field by category using `if constexpr` (struct → array → map → variant → basic). Field-count and type mismatches surface as `MessageGetResult` codes (`RESULT_MORE_FIELDS_THAN_REQUIRED`, `RESULT_INVALID_*`, etc.).
- `handleMethodCall` / `handleSignal` are guarded wrappers that only run the get if `is_method_call` / `is_signal` matches.
- `ignore()` (`IgnoreType`) skips a field; `bump()` (`BumpType`) is a hack to make single-field messages parse.
- `Variant` carries a user-supplied `parse` std::function; `ContainerVariantTemplate` (via `associateWithVariant`) lets a variant be re-instantiated per element inside arrays/maps.
- Ownership: `destroy` / `destroyComplex` walk the tree freeing what `allocateArrayElements` allocated. They live on the `TypeDestroy` base rather than on `Type` itself, because `UDBUS_FREE_TYPE` resolves `destroy` through `decltype(x)` and the single-field `Type<T>` specialisation would otherwise not have it. `routeDestroy` distinguishes two things: a **field**, handed out with `new` for one slot of a schema node, which is ours to free; and an **element**, sitting in the buffer of the array or map being walked, which the container's own `clear()` disposes of and which must never be `delete`d. `bIsContainerElement` is what tells them apart — `bWasInArrayOrMap` cannot, since it is equally true for a struct field that merely lives inside a container. The `bShouldBeFreed` / `bIsOrigin` flags on `Struct` and the `bDestroyEverything` bookkeeping decide the rest. This is subtle; changing allocation in `allocateArrayElements` requires matching changes here.

### Type tag system (`DBusUtilsTags.hpp`)
`Tag<T>` is a tag-dispatch table mapping C++ types to dbus type constants (`Tag<T>::TypeString`). `MAKE_TAG` whitelists a type; `DISALLOW_TAG` emits a compile error for unsupported ones. Deliberately forbidden: `float` (use `double`), `bool` (use `udbus_bool_t` — dbus booleans are 4 bytes), and all `std::string`/wide-string types (dbus wants UTF-8 `char*`/`const char*`). To add a supported type, add a `MAKE_TAG`. `is_array_type` / `is_map_type` concepts detect container-shaped types structurally.

`udbus_bool_t` (`DBusUtilsTags.hpp` / `DBusUtils.cpp`) is a 4-byte `dbus_bool_t` wrapper with implicit `bool` conversion — use it everywhere a dbus boolean is expected.

### Metaprogramming helpers (`DBusUtilsMeta.hpp`, `DBusUtilsStructs.hpp`)
- `IsTypeOrStruct<T>` concept restricts template parameters to `Type<...>` or `Struct<...>`, allowing single function implementations (e.g. `allocateArrayElements`, `handleMethodCallInternal`) to accept both types without code duplication or macros.
- `is_specialisation_of<Base, T>`, `is_complete<T>` are the standard detection idioms used throughout the dispatch code.

## Conventions

- Every wrapper method is `noexcept`; the library returns error codes / uses null guards instead of throwing. Keep it that way.
- When mirroring a new dbus-1 function, drop the `dbus_<class>_` prefix and add the `_raw`/`_1`/`_s` suffix per the rules above.
- After changing a header, remember downstream consumers (the framework) include these directly — keep the public surface in the four installed headers (`DBusUtils.hpp`, `DBusUtilsMeta.hpp`, `DBusUtilsStructs.hpp`, `DBusUtilsTags.hpp`) coherent.

## graphify

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

Rules:
- For codebase questions, first run `graphify query "<question>"` when graphify-out/graph.json exists. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).
