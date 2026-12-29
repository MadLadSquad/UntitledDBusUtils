/**
 * Hello everyone, I'm Stanislav Vasilev(Madman10K) and I welcome you to the worst library I have ever created.
 * Previously, I had some experience working with templates and designing wrappers around other libraries, however,
 * nothing really compares to what I've written here. I sure hope this doesn't land in history as my magnum opus, but
 * who knows :skull_emoji:
 *
 * I'm really sorry that you, for one reason or another, have to look at the internals of this godforsaken library.
 * The fact is that without extreme use of templates and systems that work around the user's input to the library and
 * the underlying dbus-1 C API, easy interaction with dbus using official channels without using Gnome or QT libraries
 * is simply impossible in C++. Of course, I can write my own library using some nice low level networking library,
 * but I decided to just go bananas here for absolutely no reason. I think that the reward is worth it, even if you,
 * the reader of this file may not agree with me. I completely understand and empathise with you and wish you well.
 *
 * May God be with you!
 */

#pragma once
#include "DBusUtilsMeta.hpp"
#include <stack>
#include <deque>
#include <cstdint>
#include <cstring>

namespace UDBus
{
    class Error
    {
    public:
        Error();
        // Adopts ownership of an existing error by moving it out of err, leaving err re-initialised and empty. Taking
        // a non-const reference (and moving) avoids the double free that a shallow struct copy of the name/message
        // pointers would cause once both this Error and err are freed.
        explicit Error(DBusError& err) noexcept;

        // The wrapper owns a DBusError whose strings are freed on destruction. Copying would shallow-copy those
        // pointers and double free them, so copying is forbidden and only moves are allowed.
        Error(const Error&) = delete;
        Error& operator=(const Error&) = delete;
        Error(Error&& other) noexcept;
        Error& operator=(Error&& other) noexcept;

        operator DBusError*() noexcept;

        void set(const char* name, const char* message) noexcept;

        static void move(DBusError* src, DBusError* dest) noexcept;
        static void move(Error& src, Error& dest) noexcept;

        bool has_name(const char* name) const noexcept;

        [[nodiscard]] bool is_set() const noexcept;

        [[nodiscard]] const char* name() const noexcept;
        [[nodiscard]] const char* message() const noexcept;

        void free() noexcept;
        ~Error();
    private:
        DBusError error = {};
    };

    class Message;

    // An abstraction on top of the regular low level iterator constructs. May be easier for some users to use, if they
    // want to be more low level and have more control over what they're pushing
    class Iterator
    {
    public:
        Iterator() = default;
        Iterator(Message& message, int type, const char* contained_signature, Iterator& it, bool bInit) noexcept;

        // The destructor closes the underlying container, so copying would double-close it. Only moves are allowed;
        // moving neutralises the source so its destructor becomes a no-op.
        Iterator(const Iterator&) = delete;
        Iterator& operator=(const Iterator&) = delete;
        Iterator(Iterator&& other) noexcept;
        Iterator& operator=(Iterator&& other) noexcept;

        /**
         * @brief Initialises the iterator for appending data. It may be pre-initialised as a sub-iterator. This should
         * only be used when setting a sub-iterator. Appending arguments to the iterator, before calling this is
         * perfectly normal.
         * @param message - A reference to the message to use the iterator on
         * @param type - The type of the iterator
         * @param contained_signature - The type signature of the sub-iterator. May be nullptr
         * @param it - A reference to a sub-iterator. The sub-iterator can be default-initialised beforehand
         * @param bInit - Whether to initialise this iterator against the message first. Only the outermost
         * iterator needs it; a sub-iterator is already positioned by the container that opened it.
         */
        void setAppend(Message& message, int type, const char* contained_signature, Iterator& it, bool bInit) noexcept;

        /**
         * @brief Initialises the iterator
         * @param message - A reference to the message to be used on the iterator
         * @param it - A reference to the sub-iterator. Can be null if only trying to get basic data
         * @param bInit - Whether to initialise the iterator, this should only be done on the iterator layer
         * @return false only when bInit was requested and the message carries no arguments at all, in which case
         * the iterator is left uninitialised and must not be read from. Always true otherwise.
         */
        bool setGet(Message& message, Iterator* it, bool bInit) noexcept;

        operator DBusMessageIter*() noexcept;

        bool append_basic(int type, const void* value) noexcept;
        bool append_fixed_array(int element_type, const void* value, int n_elements) noexcept;

        // All three are a no-op on an iterator that has no sub-iterator, which is the state a default constructed
        // one is in until setAppend or setGet gives it one.
        void close_container() noexcept;
        void abandon_container() noexcept;
        void abandon_container_if_open() noexcept;

        bool has_next() noexcept;
        bool next() noexcept;

        // CAUTION: unlike Message::get_signature, the returned string is heap-allocated by dbus-1 and must be
        // released by the caller using dbus_free()
        [[nodiscard]] char* get_signature() noexcept;
        int get_arg_type() noexcept;
        int get_element_type() noexcept;

        void recurse() noexcept;

        // CAUTION: for the string-like types (STRING, OBJECT_PATH, SIGNATURE) this does not copy anything. It
        // writes back a char* that points into the message's own buffer, so it stays valid only for as long as the
        // message does. Copy it if it has to outlive the message.
        void get_basic(void* value) noexcept;
        int get_element_count() noexcept;
        void get_fixed_array(void* value, int* n_elements) noexcept;

        ~Iterator();
    private:
        enum IteratorType
        {
            APPEND_ITERATOR,
            GET_ITERATOR,
            EMPTY,
        };

        IteratorType iteratorType = EMPTY;

        DBusMessageIter iterator{};
        Iterator* inner = nullptr;
    };

    enum MessageManipulators
    {
        BeginStruct,
        EndStruct,

        BeginVariant,
        EndVariant,

        BeginArray,
        Next,
        EndArray,

        BeginDictEntry,
        EndDictEntry,

        EndMessage
    };

    // What went wrong while a message was being streamed, reported through MessageBuilder::getResult().
    //
    // Every one of these describes a message dbus-1 either refuses outright or aborts the process over, and it has
    // no way to tell us so: dbus_message_iter_open_container asserts on a malformed contained signature, and reads
    // a negative length out of an empty one. So the builder checks the stream itself and EndMessage drops a message
    // that carries any of these rather than handing it over.
    enum MessageAppendResult
    {
        APPEND_RESULT_SUCCESS,

        // BeginArray closed straight into EndArray. dbus-1 takes an array's element type from the contained
        // signature, which is composed from the first element, so an empty array leaves nothing to compose it from.
        // Use appendEmptyArray, which is given the element type directly.
        APPEND_RESULT_EMPTY_ARRAY,

        // "()" is not a type. A struct needs at least one field.
        APPEND_RESULT_EMPTY_STRUCT,

        // A variant holds exactly one complete type, a dict entry exactly two.
        APPEND_RESULT_INVALID_VARIANT_FIELD_COUNT,
        APPEND_RESULT_INVALID_DICT_ENTRY_FIELD_COUNT,

        // Dict entries are only legal as the element type of an array.
        APPEND_RESULT_DICT_ENTRY_OUTSIDE_ARRAY,

        // An End* that does not match the container it closes, e.g. EndStruct closing a BeginArray.
        APPEND_RESULT_MISMATCHED_CONTAINER,

        // EndMessage arrived with a container still open.
        APPEND_RESULT_UNCLOSED_CONTAINER,

        // The composed contained signature is not a single complete type dbus-1 accepts. Since it is built out of
        // signatures the builder wrote itself, this means a shape it cannot express — most plausibly one past the
        // 255 byte signature cap — rather than bad text from the caller.
        APPEND_RESULT_INVALID_CONTAINED_SIGNATURE,
    };

    class MessageBuilder
    {
    public:
        MessageBuilder() noexcept = default;
        explicit MessageBuilder(Message& msg) noexcept;

        // Every deferred AppendNode event captures this builder by pointer, and nodeStack stores pointers into the
        // node tree that lives inside it. A copy would therefore run its events against the original builder, and a
        // move would leave them pointing at a dead one, so neither is allowed.
        MessageBuilder(const MessageBuilder&) = delete;
        MessageBuilder& operator=(const MessageBuilder&) = delete;
        MessageBuilder(MessageBuilder&&) = delete;
        MessageBuilder& operator=(MessageBuilder&&) = delete;

        // Points the builder at a new message and drops any nodes built so far. Re-using a builder without this
        // would replay the previous message's node tree on the next EndMessage and duplicate its contents.
        void setMessage(Message& msg) noexcept;

        // Discards everything streamed so far, returning the builder to its freshly constructed state, result
        // included. The message the builder points at is left alone.
        void reset() noexcept;

        // The first thing that went wrong while streaming, or APPEND_RESULT_SUCCESS. EndMessage refuses to send a
        // message whose stream failed validation, and deliberately leaves the result set afterwards so it can be
        // read: it is sticky until reset() or setMessage() clears it, so a builder that is re-used without either
        // will go on refusing. Checking it after EndMessage is the only way to learn that nothing was sent.
        [[nodiscard]] MessageAppendResult getResult() const noexcept;

        // Streams an array with no elements. The element type cannot be derived from elements that are not there,
        // so it is given here instead, as one complete type: "s" for as, "{sv}" for a{sv}, "(ii)" for a(ii).
        // Streaming BeginArray straight into EndArray fails for exactly this reason.
        MessageBuilder& appendEmptyArray(const char* containedSignature) noexcept;

        template<typename T>
        MessageBuilder& operator<<(const T& t) noexcept
        {
            return append(t);
        }

        // A string literal deduces T as char[N] in the overload below, and there is no Tag for an array of char, so
        // the reference to Tag<T>::TypeString in it fails to compile rather than doing the obvious thing. Decay the
        // array here and let the const char* overload take it. Binding through a const reference also picks up
        // non-const char buffers, so both spellings land in the same place.
        template<size_t N>
        MessageBuilder& append(const char (&t)[N]) noexcept
        {
            return append(static_cast<const char*>(t));
        }

        template<typename T>
        MessageBuilder& append(const T& t) noexcept
        {
            if (nodeStack.empty())
                nodeStack.push(&node);

            // Appends are deferred until EndMessage, so nothing streamed here may be referenced by address: the
            // caller's object is very often a temporary that is long gone by the time the event runs. Every value is
            // instead copied into the event that appends it, which owns it until the tree is reset or destroyed. The
            // address handed to dbus is only ever formed inside the event, so growing the tree in the meantime
            // cannot invalidate it, no matter how the nodes move around.
            if constexpr (Tag<T>::TypeString == DBUS_TYPE_STRING)
                appendStringBasic(t != nullptr ? t : "");
            else
            {
                // Every basic dbus type fits in 8 bytes, so the value travels by value and the event needs no
                // storage of its own. It rides inside a uint64_t rather than a byte array because dbus reads it
                // back through a DBusBasicValue, which is a union over uint64_t and double: the bytes have to be
                // 8 byte aligned, and only a type whose own alignment says so keeps that promise once the lambda
                // captures it.
                static_assert(sizeof(T) <= sizeof(std::uint64_t), "Basic dbus types are at most 8 bytes wide");
                std::uint64_t bytes = 0;
                std::memcpy(&bytes, &t, sizeof(T));
                appendGenericBasic(Tag<T>::TypeString, bytes);
            }
            return *this;
        }

        template<typename T>
        MessageBuilder& append(const std::vector<T>& t) noexcept
        {
            if (nodeStack.empty())
                nodeStack.push(&node);

            if constexpr (Tag<T>::TypeString == DBUS_TYPE_STRING)
            {
                // We have to pass a triple char pointer to dbus if we want to pass arrays of strings, and the
                // caller's vector already is the char** we need, so it is handed over as is. You don't want to even
                // know how previous revisions of that handled this. Here for some fun:
                // https://github.com/MadLadSquad/UntitledDBusUtils/blob/90b4afc2e66bb28a72c211f165c58c8f2687bc88/DBusUtils.hpp#L269
                //
                // Unlike the single value overload, this one borrows rather than copies. A table of string pointers
                // is not something that realistically shows up as a temporary, so the vector and the strings it
                // points at simply have to still be alive when EndMessage runs.
                appendStringArray(t.data(), t.size());
            }
            else
            {
                // As with the single value overload the elements cannot be referenced by address, because they are
                // only appended once EndMessage runs, by which point the caller's vector may be gone. They are
                // moved into the event that appends them instead.
                std::vector<char> bytes(t.size() * sizeof(T));
                if (!t.empty())
                    std::memcpy(bytes.data(), t.data(), bytes.size());
                appendArrayBasic(Tag<T>::TypeString, std::move(bytes), t.size(), sizeof(T));
            }
            return *this;
        }

    private:
        Message* message = nullptr;

        // Each of these builds the event that performs the append and hands it to pushEvent, taking its value by
        // value so that it can be moved into the event's captures and outlive the caller's copy.
        void appendGenericBasic(char type, std::uint64_t data) const noexcept;
        void appendStringBasic(std::string str) const noexcept;
        void appendArrayBasic(char type, std::vector<char> data, size_t n, size_t size) const noexcept;

        // The odd one out: strings is the caller's own table of pointers, borrowed rather than owned, so it has to
        // outlive EndMessage. See the comment at the call site.
        void appendStringArray(const void* strings, size_t n) const noexcept;

        // Shared tail of both array appends. elements points at n values of type, size bytes apart, and is only
        // ever formed inside an event, once whatever owns those values has settled.
        void appendArrayElements(char type, const char* elements, size_t n, size_t size) const noexcept;

        void appendStructureEvent(char type, const char* containedSignature) const noexcept;

        void closeContainers() const noexcept;
        void endStructure() noexcept;

        // Shared tail of every End* manipulator: rejects one that closes a different kind of container than it
        // opened, then hands over to endStructure. An End* with nothing open at all stays silently ignored, as it
        // always was — the message it produces is correct, so failing it now would reject streams that work today.
        void endContainer(const char* expected) noexcept;

        // Records the first failure and keeps it. Later ones are consequences of it far more often than they are
        // separate mistakes, and the first is the one that points at the line the caller has to fix.
        void fail(MessageAppendResult r) noexcept;

        // Empties the node tree without touching the result, so that EndMessage can retire a spent tree and still
        // leave the caller something to read.
        void resetTree() noexcept;

        struct AppendNode
        {
            std::vector<AppendNode> children{};
            std::function<void(AppendNode&)> event = [](AppendNode&) -> void {};
            std::string signature{};
            std::string innerSignature{};
            bool bIgnore = false;
        };

        // Files a finished append event as a node of the tree. Nothing is ever appended eagerly, not even at the
        // root with no container open, so that the message comes out in streaming order. See the call site.
        void pushEvent(std::function<void(AppendNode&)> f, const char* signature) const noexcept;

        static void sendMessage(AppendNode& node) noexcept;

        // Writes one node's complete type onto signature. A container that carries its own contained signature —
        // an array or a variant — contributes only that, never a second walk of its children.
        static void getSignature(AppendNode& node, std::string& signature) noexcept;

        // Composes the single complete type an array or variant hands to dbus_message_iter_open_container and parks
        // it in the node's innerSignature for the deferred event to read, then validates it.
        void composeContained(AppendNode& container) noexcept;

        // Whether dbus-1 reads signature as exactly one complete type. Also where the 255 byte cap is caught.
        static bool validateSingle(const std::string& signature) noexcept;

        // How many values a container actually holds, ignoring the close-container sentinel endStructure files
        // alongside them.
        static size_t fieldCount(const AppendNode& container) noexcept;

        AppendNode node{};
        std::stack<AppendNode*> nodeStack;
        size_t layerDepth = 0;
        MessageAppendResult result = APPEND_RESULT_SUCCESS;
    };
    template<> MessageBuilder& MessageBuilder::append<MessageManipulators>(const MessageManipulators& op) noexcept;

    enum MessageGetResult
    {
        RESULT_SUCCESS,

        RESULT_NOT_CALLED,

        RESULT_MORE_FIELDS_THAN_REQUIRED,
        RESULT_LESS_FIELDS_THAN_REQUIRED,

        RESULT_INVALID_BASIC_TYPE,
        RESULT_INVALID_STRUCT_TYPE,
        RESULT_INVALID_ARRAY_TYPE,
        RESULT_INVALID_DICTIONARY_TYPE,
        RESULT_INVALID_DICTIONARY_KEY,
        RESULT_INVALID_VARIANT_TYPE,
        RESULT_INVALID_VARIANT_PARSING,
    };

    // An abstraction on top of DBusMessage* to support RAII and make calls more concise. All functions that return a
    // DBusMessage* are also replicated here as member functions without the "dbus_message" prefix.
    //
    // Any functions with a postfix of "_raw" or "_1" are named so due to C++ rules on function overloading.
    // So-called "raw functions" simply take a raw libdbus-1 type, instead of our custom type.
    //
    // LIFETIME OF READ STRINGS: nothing on the get path copies string data. A char* or const char* filled in by
    // handleMessage, handleMethodCall or handleSignal — including one used as a map key — points into this
    // message's own buffer. The destructor unrefs the message and every one of those pointers dangles with it, so
    // a schema that outlives the message it was filled from has to copy them out first. This is also why the tree
    // that UDBUS_FREE_TYPE walks never frees a string: it does not own one.
    class Message
    {
    public:
        Message() = default;
        explicit Message(DBusMessage* msg) noexcept;

        // The destructor unrefs the underlying DBusMessage, so copying would double-unref it (and shallow-copy the
        // iterator stacks, whose Iterators point back into the original deques). Only moves are allowed.
        Message(const Message&) = delete;
        Message& operator=(const Message&) = delete;
        Message(Message&& other) noexcept;
        Message& operator=(Message&& other) noexcept;

        operator DBusMessage*() const noexcept;

        void new_1(int messageType) noexcept;

        void new_method_call(const char* bus_name, const char* path, const char* interface, const char* func) noexcept;

        void new_method_return(Message& method_call) noexcept;
        void new_method_return(DBusMessage* method_call) noexcept;
        static Message new_method_return_s(Message& method_call) noexcept;
        static Message new_method_return_s(DBusMessage* method_call) noexcept;

        template<typename T, typename... T2>
        MessageGetResult handleMethodCall(const char* interface, const char* method, Type<T, T2...>& t) noexcept
        {
            if (is_method_call(interface, method))
                return handleMessage(t);
            return RESULT_NOT_CALLED;
        }

        template<typename T, typename... T2>
        MessageGetResult handleSignal(const char* interface, const char* method, Type<T, T2...>& t) noexcept
        {
            if (is_signal(interface, method))
                return handleMessage(t);
            return RESULT_NOT_CALLED;
        }

        void new_signal(const char* path, const char* interface, const char* name) noexcept;

        void new_error(Message& reply_to, const char* error_name, const char* error_message) noexcept;
        void new_error_raw(DBusMessage* reply_to, const char* error_name, const char* error_message) noexcept;

        void copy(Message& reply_to) noexcept;
        void copy(const DBusMessage* reply_to) noexcept;

        void ref(Message& reply_to) noexcept;
        void ref(DBusMessage* reply_to) noexcept;

        void unref() noexcept;

        void demarshal(const char* str, int len, DBusError* error) noexcept;

        void pending_call_steal_reply(DBusPendingCall* pending) noexcept;

        [[nodiscard]] udbus_bool_t is_valid() const noexcept;

        udbus_bool_t is_method_call(const char* iface, const char* method) const noexcept;
        udbus_bool_t is_signal(const char* iface, const char* method) const noexcept;

        [[nodiscard]] int get_type() const noexcept;

        [[nodiscard]] const char* get_error_name() const noexcept;
        udbus_bool_t set_error_name(const char* name) const noexcept;

        [[nodiscard]] const char* get_interface() const noexcept;
        [[nodiscard]] udbus_bool_t has_interface(const char* interface) const noexcept;
        [[nodiscard]] udbus_bool_t set_interface(const char* interface) const noexcept;

        [[nodiscard]] const char* get_member() const noexcept;
        [[nodiscard]] udbus_bool_t has_member(const char* member) const noexcept;
        [[nodiscard]] udbus_bool_t set_member(const char* member) const noexcept;

        [[nodiscard]] const char* get_path() const noexcept;
        [[nodiscard]] udbus_bool_t has_path(const char* path) const noexcept;
        [[nodiscard]] udbus_bool_t set_path(const char* object_path) const noexcept;

        [[nodiscard]] const char* get_sender() const noexcept;
        [[nodiscard]] udbus_bool_t has_sender(const char* sender) const noexcept;
        [[nodiscard]] udbus_bool_t set_sender(const char* sender) const noexcept;

        [[nodiscard]] const char* get_destination() const noexcept;
        [[nodiscard]] udbus_bool_t set_destination(const char* destination) const noexcept;

        // The returned string is owned by the message and is valid until the message is destroyed. Do NOT free it.
        // Note that the similarly named Iterator::get_signature does return a string that must be freed.
        [[nodiscard]] const char* get_signature() const noexcept;
        [[nodiscard]] udbus_bool_t has_signature(const char* signature) const noexcept;

        void set_no_reply(dbus_bool_t no_reply) const noexcept;
        [[nodiscard]] udbus_bool_t get_no_reply() const noexcept;

        // Use this to pass to function arguments
        [[nodiscard]] DBusMessage* get() const noexcept;

        DBusMessage** getMessagePointer() noexcept;

        void setUserPointer(void* ptr) noexcept;

        template<typename T, typename... T2>
        MessageGetResult handleMessage(Type<T, T2...>& t, UDBus::Iterator* iterator = nullptr) noexcept
        {
            if (iterator == nullptr)
            {
                iteratorStack.clear();
                bInitialGet = true;

                auto& latest = iteratorStack.emplace_back();
                auto& last = iteratorStack.emplace_back();
                if (!latest.setGet(*this, &last, true))
                {
                    // The message has no arguments at all, so there is nothing to walk. Reading the uninitialised
                    // iterator anyway would report whichever type check happened to run first, which is why an
                    // empty reply used to surface as RESULT_INVALID_BASIC_TYPE instead of a field count error.
                    iteratorStack.clear();
                    // A schema consisting of nothing but a bump or an ignore describes exactly this empty message.
                    if constexpr (sizeof...(T2) == 0 && (std::is_same_v<T, BumpType> || std::is_same_v<T, IgnoreType>))
                        return RESULT_SUCCESS;
                    else
                        return RESULT_LESS_FIELDS_THAN_REQUIRED;
                }
            }

            auto result = handleMethodCallInternal(t);

            if (iterator == nullptr)
            {
                iteratorStack.clear();
                variantStack.clear();
                bInitialGet = true;
            }

            return result;
        }

        ~Message() noexcept;
    private:
        friend class MessageBuilder;

        DBusMessage* message = nullptr;

        std::deque<Iterator> iteratorStack{};
        // Contains variant structs that will be called for an array of dictionary of variants.
        std::deque<Variant*> variantStack{};

        void setupContainer(Iterator& it) noexcept;
        void endContainer() noexcept;

        void* userPointer = nullptr;

        // Builds the fields of one element of an array or a map. Elements are default constructed by the container,
        // so every field is allocated here rather than taken from the schema the user wrote.
        template<IsTypeOrStruct TNode>
        void allocateArrayElements(TNode& t) noexcept
        {
            using TT = std::remove_pointer_t<decltype(t.data)>;

            // A ContainerVariantTemplate carries the association between a container and a Variant, and that
            // association only exists in the object the user built with associateWithVariant. A per-element copy has
            // no way to recover it, so it would be allocated with both of its pointers left null and crash on the
            // first dereference in HANDLE_CONTAINER_VARIANT_TEMPLATES. Reject it at compile time instead.
            static_assert(!is_specialisation_of<ContainerVariantTemplate, TT>::value,
                          "A ContainerVariantTemplate cannot be a field of a struct nested inside an array or a map, "
                          "because each element is built from scratch and cannot recover the variant it was "
                          "associated with. Associate the container itself using associateWithVariant instead.");

            if constexpr (is_specialisation_of<UDBus::Struct, TT>{})
            {
                t.data = new TT{};
                allocateArrayElements(*t.data);
                t.data->bShouldBeFreed = true;
            }
            else if constexpr (std::is_same_v<Variant, TT>)
            {
                t.data = new TT{};
                // A default constructed Variant parses nothing and would silently drop this field, so seed it from
                // the template the enclosing container was associated with. This mirrors what routeType already
                // does for a Variant that is itself an element of a container.
                if (!variantStack.empty() && variantStack.back() != nullptr)
                    *t.data = *variantStack.back();
            }
            else if constexpr (std::is_same_v<IgnoreType, TT>)
            {
                // Nothing is ever read out of a placeholder — routeType skips both of them — so every element can
                // share the one static instead of owning a byte of its own. That also keeps routeDestroy's rule
                // that these are never deleted true without leaking anything.
                t.data = &ignore();
            }
            else if constexpr (std::is_same_v<BumpType, TT>)
                t.data = &bump();
            else
                t.data = new TT{};

            if (t.next() != nullptr)
                allocateArrayElements(*t.next());
        }

#define CHECK_SUCCESS(x) auto result = x; if (result != RESULT_SUCCESS) return result

        template<typename TT>
        MessageGetResult routeType(TT& t, UDBus::Iterator& it, int type, bool bAllocateStructs, const bool bPopVariant) noexcept
        {
            if constexpr (UDBus::is_specialisation_of<UDBus::Struct, TT>{})
            {
                CHECK_SUCCESS(handleStructType(it, type, t, bAllocateStructs));
            }
            else if constexpr (std::is_same_v<Variant, TT>)
            {
                if (bPopVariant)
                {
                    // The variant to parse with is the one associateWithVariant pushed for the enclosing container.
                    // A container of plain Variants never goes through associateWithVariant and so never pushes
                    // anything, which left back() reading off an empty deque. There is nothing to fall back on
                    // either: elements are default constructed by allocateArrayElements, so t only ever carries the
                    // do-nothing parse that would drop the field without a word. Say so instead.
                    if (variantStack.empty() || variantStack.back() == nullptr)
                        return RESULT_INVALID_VARIANT_PARSING;

                    CHECK_SUCCESS(handleVariants(it, *variantStack.back()));
                    // Don't forget that variant templates just store a template so we have to make a copy every time
                    // if we want our data to persist
                    t = *variantStack.back();
                }
                else
                {
                    CHECK_SUCCESS(handleVariants(it, t));
                }
            }
            else if constexpr (is_array_type<TT>)
            {
                CHECK_SUCCESS(handleArray(it, type, t));
            }
            else if constexpr (is_map_type<TT>)
            {
                CHECK_SUCCESS(handleDictionaries(it, type, t));
            }
            else if constexpr (!std::is_same_v<IgnoreType, TT> && !std::is_same_v<BumpType, TT>)
            {
                CHECK_SUCCESS(handleBasicType<TT>(it, type, &t));
            }

            // Note that a ContainerVariantTemplate never reaches this function: HANDLE_CONTAINER_VARIANT_TEMPLATES
            // always unwraps it and passes the inner type instead, so TT here is only ever that inner type. The
            // macro pushes onto variantStack, and the matching pop lives at the end of handleMethodCallInternal,
            // the only expansion site whose TT can actually be a ContainerVariantTemplate (in handleArray and
            // handleDictionaries, TT is the container itself, which never is one).
            return RESULT_SUCCESS;
        }

#define HANDLE_CONTAINER_VARIANT_TEMPLATES(x, itt, typee, bAllocateStructs, bPopVariant)                \
if constexpr (UDBus::is_specialisation_of<ContainerVariantTemplate, TT>{})                              \
{                                                                                                       \
    variantStack.emplace_back((x).v);                                                                   \
    CHECK_SUCCESS(routeType(x->t, itt, typee, bAllocateStructs, bPopVariant));                          \
}                                                                                                       \
else                                                                                                    \
{                                                                                                       \
    CHECK_SUCCESS(routeType(x, itt, typee, bAllocateStructs, bPopVariant));                             \
}

        template<IsTypeOrStruct TNode>
        MessageGetResult handleMethodCallInternal(TNode& t) noexcept
        {
            using TT = std::remove_pointer_t<decltype(t.data)>;

            Iterator* it = &(*iteratorStack.rbegin());
            if (bInitialGet)
            {
                // Element before the last element
                it = &(*(iteratorStack.rbegin() + 1));
            }

            auto type = it->get_arg_type();
            HANDLE_CONTAINER_VARIANT_TEMPLATES(*t.data, *it, type, false, false)

            if (it->next())
            {
                if (t.next() != nullptr)
                {
                    CHECK_SUCCESS(handleMethodCallInternal(*t.next()));
                }
                else if (!std::is_same<BumpType, TT>::value)
                    return RESULT_MORE_FIELDS_THAN_REQUIRED;
            }
            // Return this error if all of these evaluate to true:
            // 1. There is no data in the data stream but there is data in the structure
            // 2. The item is not a bump type
            // 3. The next item is not a bump type with checks for both Type<BumpType> and Struct<BumpType>
            //
            // Fun fact: it might seem more intuitive to dereference next as in `decltype(t.next())` and then checking
            // against Type<BumpType>/Struct<BumpType>, however, next is market as a constexpr function, which means
            // that since it returns nullptr the resulting type will not be any of the 2 expected types, but rather
            // std::nullptr_t. This took me 1.5 hours to debug... If only I were paid to develop this project...
            else if (t.next() != nullptr && !std::is_same<BumpType, TT>::value)
                if constexpr (!std::is_same<decltype(t.next()), Type<BumpType>*>::value && !std::is_same<decltype(t.next()), Struct<BumpType>*>::value)
                    return RESULT_LESS_FIELDS_THAN_REQUIRED;

            if constexpr (UDBus::is_specialisation_of<ContainerVariantTemplate, TT>{})
                variantStack.pop_back();
            return RESULT_SUCCESS;
        }

        template<typename T>
        MessageGetResult handleBasicType(Iterator& it, int type, void* data) noexcept
        {
            // Make an exception for object paths as strings
            if (type == Tag<T>::TypeString || (type == DBUS_TYPE_OBJECT_PATH && Tag<T>::TypeString == DBUS_TYPE_STRING))
                it.get_basic((void*)data);
            else
                return RESULT_INVALID_BASIC_TYPE;
            return RESULT_SUCCESS;
        }

        template<typename T, typename ...T2>
        MessageGetResult handleStructType(Iterator& it, const int type, Struct<T, T2...>& s, const bool bAllocateArrayElements) noexcept
        {
            if (type == DBUS_TYPE_STRUCT)
            {
                setupContainer(it);
                if (bAllocateArrayElements)
                {
                    allocateArrayElements(s);
                    s.bIsOrigin = true;
                }

                CHECK_SUCCESS(handleMethodCallInternal(s));
                endContainer();
            }
            else
                return RESULT_INVALID_STRUCT_TYPE;
            return RESULT_SUCCESS;
        }

        template<typename TT>
        MessageGetResult handleArray(Iterator& it, const int type, TT& t) noexcept
        {
            if (type != DBUS_TYPE_ARRAY)
                return RESULT_INVALID_ARRAY_TYPE;
            setupContainer(it);
            while (iteratorStack.back().get_arg_type() != DBUS_TYPE_INVALID)
            {
                auto& current = iteratorStack.back();
                auto& el = t.emplace_back();

                HANDLE_CONTAINER_VARIANT_TEMPLATES(el, current, current.get_arg_type(), true, true);

                current.next();
            }
            endContainer();
            return RESULT_SUCCESS;
        }

        template<typename TT>
        MessageGetResult handleDictionaries(Iterator& it, const int type, TT& t) noexcept
        {
            if (type != DBUS_TYPE_ARRAY)
                return RESULT_INVALID_DICTIONARY_TYPE;
            setupContainer(it);
            while (iteratorStack.back().get_arg_type() != DBUS_TYPE_INVALID)
            {
                auto& current = iteratorStack.back();
                setupContainer(current);
                auto& nit = iteratorStack.back();

                // Read the key into a local first. Inserting a default constructed entry and then writing the real
                // key into it through the pair's const first member files the node under whatever the default key
                // compared or hashed as, and nothing re-files it afterwards: the map keeps every pair, in an order
                // its own comparator disagrees with, and find() misses all of them.
                typename TT::key_type key{};
                if constexpr (is_complete<Tag<typename TT::key_type>>{} && !is_array_type<typename TT::key_type>)
                {
                    CHECK_SUCCESS(handleBasicType<typename TT::key_type>(nit, nit.get_arg_type(), &key));
                }
                else
                    return RESULT_INVALID_DICTIONARY_KEY;

                nit.next(); // Move to the value

                // Now that the key is known the entry can be placed properly, and the value filled in afterwards
                // through the iterator, which stays valid because the key is never touched again.
                const auto el = t.emplace(typename TT::value_type{ key, typename TT::mapped_type{} });
                HANDLE_CONTAINER_VARIANT_TEMPLATES(el.first->second, nit, nit.get_arg_type(), true, true);

                endContainer();
                current.next();
            }
            endContainer();
            return RESULT_SUCCESS;
        }

        MessageGetResult handleVariants(Iterator& current, Variant& data) noexcept;

        bool bInitialGet = true;
    };

    class PendingCall;

    class Connection
    {
    public:
        Connection() = default;
        explicit Connection(DBusConnection* conn) noexcept;

        // The destructor unrefs (and closes, for private connections) the underlying DBusConnection, so copying would
        // double-release it. Only moves are allowed.
        Connection(const Connection&) = delete;
        Connection& operator=(const Connection&) = delete;
        Connection(Connection&& other) noexcept;
        Connection& operator=(Connection&& other) noexcept;

        operator DBusConnection*() const noexcept;

        void bus_get(DBusBusType type, Error& error) noexcept;
        void bus_get_private(DBusBusType type, Error& error) noexcept;
        void bus_add_match(const char* rule, Error& error) const noexcept;
        void bus_remove_match(const char* rule, Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t bus_register(Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t bus_set_unique_name(const char* unique_name) const noexcept;
        [[nodiscard]] const char* bus_get_unique_name() const noexcept;

        [[nodiscard]] unsigned long bus_get_unix_user(const char* name, Error& error) const noexcept;

        // CAUTION: the returned string is heap-allocated by dbus-1 and must be released by the caller using
        // dbus_free()
        [[nodiscard]] char* bus_get_id(Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t get_is_connected() const noexcept;

        [[nodiscard]] int request_name(const char* name, unsigned int flags, Error& error) const noexcept;
        [[nodiscard]] int release_name(const char* name, Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t bus_start_service_by_name(const char* name, dbus_uint32_t flags, dbus_uint32_t* reply, Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t bus_name_has_owner(const char* name, Error& error) const noexcept;

        [[nodiscard]] udbus_bool_t read_write(int timeout_milliseconds) const noexcept;
        [[nodiscard]] udbus_bool_t read_write_dispatch(int timeout_milliseconds) const noexcept;

        [[nodiscard]] Message pop_message() const noexcept;

        void open(const char* address, Error& error) noexcept;
        void open_private(const char* address, Error& error) noexcept;

        void ref(const Connection& conn) noexcept;
        void ref(DBusConnection* conn) noexcept;

        void unref() noexcept;
        void close() const noexcept;

        void flush() const noexcept;

        udbus_bool_t send(Message& message, dbus_uint32_t* client_serial) const noexcept;
        udbus_bool_t send_with_reply(Message& message, PendingCall& pending_return, int timeout_milliseconds) const noexcept;
        Message send_with_reply_and_block(Message& message, int timeout_milliseconds, Error& error) const noexcept;

        void set_exit_on_disconnect(dbus_bool_t exit_on_disconnect) const noexcept;

        ~Connection() noexcept;
    private:
        DBusConnection* connection = nullptr;
        // Private connections (bus_get_private/open_private) must be closed before the final unref, unlike shared
        // connections which must only be unref'd. Tracked here so the destructor releases the connection correctly.
        bool bPrivate = false;
    };

    class PendingCall
    {
    public:
        PendingCall() = default;

        // The destructor unrefs the underlying DBusPendingCall, so copying would double-unref it. Only moves allowed.
        PendingCall(const PendingCall&) = delete;
        PendingCall& operator=(const PendingCall&) = delete;
        PendingCall(PendingCall&& other) noexcept;
        PendingCall& operator=(PendingCall&& other) noexcept;

        operator DBusPendingCall*() const noexcept;
        operator DBusPendingCall**() noexcept;

        void ref(DBusPendingCall* p) noexcept;
        void ref(const PendingCall& p) noexcept;

        void unref() noexcept;

        udbus_bool_t set_notify(DBusPendingCallNotifyFunction function, void* user_data, DBusFreeFunction free_user_data) const noexcept;

        void cancel() const noexcept;
        [[nodiscard]] udbus_bool_t get_completed() const noexcept;

        void block() const noexcept;

        udbus_bool_t set_data(dbus_int32_t slot, void* data, DBusFreeFunction free_data_func) const noexcept;
        [[nodiscard]] void* get_data(dbus_int32_t slot) const noexcept;

        ~PendingCall() noexcept;
    private:
        DBusPendingCall* pending = nullptr;

    };
}
