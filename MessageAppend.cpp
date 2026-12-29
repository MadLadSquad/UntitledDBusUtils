#include "DBusUtils.hpp"

UDBus::MessageBuilder::MessageBuilder(Message& msg) noexcept
{
    setMessage(msg);
}

void UDBus::MessageBuilder::setMessage(Message& msg) noexcept
{
    this->message = &msg;
    reset();
}

void UDBus::MessageBuilder::reset() noexcept
{
    resetTree();
    result = APPEND_RESULT_SUCCESS;
}

void UDBus::MessageBuilder::resetTree() noexcept
{
    // The nodes own every value that was streamed into them, so dropping the tree drops that storage with it
    node = AppendNode{};
    nodeStack = {};
    layerDepth = 0;
    nodeStack.push(&node);
}

UDBus::MessageAppendResult UDBus::MessageBuilder::getResult() const noexcept
{
    return result;
}

void UDBus::MessageBuilder::fail(const MessageAppendResult r) noexcept
{
    if (result == APPEND_RESULT_SUCCESS)
        result = r;
}

size_t UDBus::MessageBuilder::fieldCount(const AppendNode& container) noexcept
{
    size_t n = 0;
    for (const auto& a : container.children)
        if (!(a.bIgnore && a.signature.empty()))
            n++;
    return n;
}

void UDBus::MessageBuilder::pushEvent(std::function<void(AppendNode&)> f, const char* signature) const noexcept
{
    // Every append becomes a node, including one made at the root with no container open. Running those on the spot
    // instead looks like a harmless shortcut, since there is nothing to wait for, but containers are always deferred
    // to EndMessage: a value streamed after a closed root level container would overtake it and land in the message
    // first, silently, with a signature to match. Deferring everything keeps the message in streaming order.
    nodeStack.top()->children.emplace_back(AppendNode{
        .children = {},
        .event = std::move(f),
        .signature = signature
    });
}

void UDBus::MessageBuilder::appendGenericBasic(const char type, const std::uint64_t data) const noexcept
{
    // data is captured by value, so the bytes live in the event and their address is taken below, at the moment
    // dbus is actually handed them
    auto f = [type, data, this](AppendNode&) -> void
    {
        // If the iterator stack is empty it means that we can freely append to a generic iterator
        if (message->iteratorStack.empty())
        {
            DBusMessageIter iter;
            dbus_message_iter_init_append(message->get(), &iter);
            dbus_message_iter_append_basic(&iter, type, &data);
            return;
        }

        // Else append to the deepest iterator always
        message->iteratorStack.back().append_basic(type, &data);
    };

    const char signature[2] = { type, '\0' };
    pushEvent(std::move(f), signature);
}

void UDBus::MessageBuilder::appendStringBasic(std::string str) const noexcept
{
    // dbus reads the string through a pointer to a pointer, so the event owns the characters and forms the
    // intermediate pointer itself when it runs
    auto f = [str = std::move(str), this](AppendNode&) -> void
    {
        const char* ptr = str.c_str();
        if (message->iteratorStack.empty())
        {
            DBusMessageIter iter;
            dbus_message_iter_init_append(message->get(), &iter);
            dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &ptr);
            return;
        }

        message->iteratorStack.back().append_basic(DBUS_TYPE_STRING, &ptr);
    };

    pushEvent(std::move(f), DBUS_TYPE_STRING_AS_STRING);
}

void UDBus::MessageBuilder::appendArrayElements(const char type, const char* elements, const size_t n, const size_t size) const noexcept
{
    // dbus reads through the pointer it is handed even when there is nothing to read, so an empty array still has
    // to be given something valid to point at
    static constexpr char placeholder[sizeof(void*)]{};
    if (elements == nullptr)
        elements = placeholder;

    // If the iterator stack is empty we can append the array directly
    if (message->iteratorStack.empty())
    {
        // The element count has to be passed as an int: dbus_message_append_args is variadic and reads it with
        // va_arg(args, int), so handing it a size_t reads the wrong number of bytes on any ABI where the two
        // differ in size or placement.
        dbus_message_append_args(message->get(), DBUS_TYPE_ARRAY, type, &elements, static_cast<int>(n), DBUS_TYPE_INVALID);
        return;
    }

    // Otherwise, get the parent iterator and create a child iterator
    auto& parent = message->iteratorStack.back();
    auto& child = message->iteratorStack.emplace_back();
    const char signature[] = { type, '\0' };

    // Assign the child to the parent
    parent.setAppend(*message, DBUS_TYPE_ARRAY, signature, child, false);
    for (size_t i = 0; i < n; i++)
        child.append_basic(type, elements + (i * size)); // Walk the elements a stride at a time
    closeContainers();
}

void UDBus::MessageBuilder::appendArrayBasic(const char type, std::vector<char> data, const size_t n, const size_t size) const noexcept
{
    // The elements are moved into the event, which is the only place their address may be taken
    auto f = [type, data = std::move(data), n, size, this](AppendNode&) -> void
    {
        appendArrayElements(type, data.data(), n, size);
    };

    const char signature[] = { DBUS_TYPE_ARRAY, type, '\0' };
    pushEvent(std::move(f), signature);
}

void UDBus::MessageBuilder::appendStringArray(const void* strings, const size_t n) const noexcept
{
    // Nothing is copied here: strings is the caller's table of char*, and both it and the strings it points at are
    // expected to still be there when the event runs
    auto f = [strings, n, this](AppendNode&) -> void
    {
        appendArrayElements(DBUS_TYPE_STRING, static_cast<const char*>(strings), n, sizeof(const char*));
    };

    pushEvent(std::move(f), DBUS_TYPE_ARRAY_AS_STRING DBUS_TYPE_STRING_AS_STRING);
}

void UDBus::MessageBuilder::appendStructureEvent(const char type, const char* containedSignature) const noexcept
{
    bool bRootIterator = false;
    auto& stack = message->iteratorStack;
    if (stack.empty())
        bRootIterator = true;

    auto& parent = bRootIterator ? stack.emplace_back() : stack.back();
    auto& child = stack.emplace_back();

    parent.setAppend(*message, type, containedSignature, child, bRootIterator);
}

void UDBus::MessageBuilder::sendMessage(AppendNode& node) noexcept
{
    node.event(node);
    for (auto& a : node.children)
        sendMessage(a);
}

void UDBus::MessageBuilder::getSignature(AppendNode& node, std::string& signature) noexcept
{
    // The close-container sentinel endStructure files carries no type of its own
    if (node.bIgnore && node.signature.empty())
        return;

    // An array's element type was composed at its own EndArray and is sitting in innerSignature. Walking the
    // children again here would write those element types a second time, on top of it, and that is what turned
    // a(ai) into a(aii): a single complete type, so dbus-1 does not truncate it away, and one it cannot append.
    if (node.signature == DBUS_TYPE_ARRAY_AS_STRING)
    {
        signature += DBUS_TYPE_ARRAY_AS_STRING;
        signature += node.innerSignature;
        return;
    }

    // "v" is the whole of a variant's type. What it holds is described inside the message body, not out here.
    if (node.signature == DBUS_TYPE_VARIANT_AS_STRING)
    {
        signature += DBUS_TYPE_VARIANT_AS_STRING;
        return;
    }

    // Structs and dict entries are the only containers whose type really is the concatenation of every field, so
    // they are the only ones that recurse. Their fields are wrapped in () and {} respectively.
    if (node.signature == DBUS_TYPE_STRUCT_AS_STRING || node.signature == DBUS_TYPE_DICT_ENTRY_AS_STRING)
    {
        const bool bStruct = node.signature == DBUS_TYPE_STRUCT_AS_STRING;
        signature += bStruct ? DBUS_STRUCT_BEGIN_CHAR_AS_STRING : DBUS_DICT_ENTRY_BEGIN_CHAR_AS_STRING;
        for (auto& a : node.children)
            getSignature(a, signature);
        signature += bStruct ? DBUS_STRUCT_END_CHAR_AS_STRING : DBUS_DICT_ENTRY_END_CHAR_AS_STRING;
        return;
    }

    // A basic type, or one of the ready-made array signatures appendArrayBasic, appendStringArray and
    // appendEmptyArray push ("ai", "as", "a{sv}"): a complete type already, and childless either way.
    signature += node.signature;
}

void UDBus::MessageBuilder::composeContained(AppendNode& container) noexcept
{
    // Exactly one complete type, taken from the first field. dbus-1 reads no further than that out of a contained
    // signature, so composing it from every element was wrong even where the truncation hid it — and where the
    // concatenation happened to form one complete type of its own, nothing truncated and the append aborted.
    container.innerSignature.clear();
    for (auto& a : container.children)
    {
        if (a.bIgnore && a.signature.empty())
            continue;
        getSignature(a, container.innerSignature);
        break;
    }

    // Composed entirely out of signatures written above, so a rejection here is a shape this builder cannot
    // express rather than bad text from the caller. Asking dbus-1 up front turns what would be an assertion
    // failure inside dbus_message_iter_open_container into a result code.
    //
    // An array is validated as the whole array type rather than as its contained part, because a dict entry is a
    // complete type only as the element of one: "{sv}" on its own is rejected, "a{sv}" is not. A variant's
    // contained signature has no such wrapper and stands alone.
    if (!validateSingle(container.signature == DBUS_TYPE_ARRAY_AS_STRING
                        ? DBUS_TYPE_ARRAY_AS_STRING + container.innerSignature
                        : container.innerSignature))
        fail(APPEND_RESULT_INVALID_CONTAINED_SIGNATURE);
}

bool UDBus::MessageBuilder::validateSingle(const std::string& signature) noexcept
{
    DBusError err;
    dbus_error_init(&err);
    // Also where the 255 byte signature cap is enforced, which used to be an assertion failure inside
    // dbus_message_iter_open_container
    const bool bValid = dbus_signature_validate_single(signature.c_str(), &err);
    dbus_error_free(&err);
    return bValid;
}

UDBus::MessageBuilder& UDBus::MessageBuilder::appendEmptyArray(const char* containedSignature) noexcept
{
    if (nodeStack.empty())
        nodeStack.push(&node);

    // Checked as the whole array type for the same reason composeContained does it: "{sv}" alone is not a complete
    // type, "a{sv}" is, and a{sv} is the shape callers reach for most.
    const std::string signature = DBUS_TYPE_ARRAY_AS_STRING + std::string(containedSignature != nullptr ? containedSignature : "");
    if (containedSignature == nullptr || *containedSignature == '\0' || !validateSingle(signature))
    {
        fail(APPEND_RESULT_EMPTY_ARRAY);
        return *this;
    }

    // Opened and closed inside the one event. There are no elements to stream in between, and filing the close as
    // a node of its own would leave the container open across whatever is appended after it.
    auto f = [contained = std::string(containedSignature), this](AppendNode&) -> void
    {
        appendStructureEvent(DBUS_TYPE_ARRAY, contained.c_str());
        closeContainers();
    };

    // The node carries the whole array type, complete on its own, so a container holding this one takes it as is
    pushEvent(std::move(f), signature.c_str());
    return *this;
}

#define BEGIN_GENERIC_STRUCTURE(type, typeString, containedSignature)               \
    {                                                                               \
        auto& a = nodeStack.top()->children.emplace_back(AppendNode{                \
            .children = {},                                                         \
            .event = [this](const AppendNode& n) -> void                            \
            {                                                                       \
                appendStructureEvent(type, containedSignature);                     \
            },                                                                      \
            .signature = typeString,                                                \
        });                                                                         \
        nodeStack.push(&a);                                                         \
        layerDepth++;                                                               \
    }

template <>
UDBus::MessageBuilder& UDBus::MessageBuilder::append<UDBus::MessageManipulators>(const MessageManipulators& op) noexcept
{
    // The value overload of append() pushes the root node lazily, and the manipulators have to do the same: a
    // builder whose very first streamed item is a container would otherwise call top() on an empty stack.
    if (nodeStack.empty())
        nodeStack.push(&node);

    // Whether there is actually a container open to be closed, read before any of the End* cases closes one. A
    // stray End* leaves this false and every check below is skipped, exactly as endContainer skips the close.
    const bool bOpen = layerDepth != 0 && nodeStack.size() > 1;

    switch (op)
    {
    case BeginStruct:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_STRUCT, DBUS_TYPE_STRUCT_AS_STRING, nullptr);
        break;
    case EndStruct:
        // "()" is not a type, and dbus-1 sends it without complaint
        if (bOpen && nodeStack.top()->signature == DBUS_TYPE_STRUCT_AS_STRING && fieldCount(*nodeStack.top()) == 0)
            fail(APPEND_RESULT_EMPTY_STRUCT);
        endContainer(DBUS_TYPE_STRUCT_AS_STRING);
        break;

    case BeginVariant:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_VARIANT, DBUS_TYPE_VARIANT_AS_STRING, n.innerSignature.c_str());
        break;
    case EndVariant:
        if (bOpen && nodeStack.top()->signature == DBUS_TYPE_VARIANT_AS_STRING)
        {
            // A variant holds one complete type. None leaves nothing to open the container with, more than one
            // leaves everything past the first with no type to be appended under.
            if (fieldCount(*nodeStack.top()) != 1)
                fail(APPEND_RESULT_INVALID_VARIANT_FIELD_COUNT);
            else
                composeContained(*nodeStack.top());
        }
        endContainer(DBUS_TYPE_VARIANT_AS_STRING);
        break;

    case BeginArray:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_ARRAY, DBUS_TYPE_ARRAY_AS_STRING, n.innerSignature.c_str());
        break;
    case Next:
        // A separator between array elements, kept because it reads well at the call site. It used to clear the
        // container's innerSignature, which never had an effect on anything: EndArray fills that field afterwards,
        // from the elements, and overwrites whatever Next did to it.
        break;
    case EndArray:
        if (bOpen && nodeStack.top()->signature == DBUS_TYPE_ARRAY_AS_STRING)
        {
            // With no elements there is no first element to take the contained signature from, and an empty one
            // makes dbus-1 memset a negative length. appendEmptyArray is the way to send one of these.
            if (fieldCount(*nodeStack.top()) == 0)
                fail(APPEND_RESULT_EMPTY_ARRAY);
            else
                composeContained(*nodeStack.top());
        }
        endContainer(DBUS_TYPE_ARRAY_AS_STRING);
        break;


    case BeginDictEntry:
        // A dict entry is only ever the element type of an array. Anywhere else it is not a type at all, and the
        // signature it produces ("{ii}" at the top level, say) is one dbus-1 will not parse back.
        if (nodeStack.top()->signature != DBUS_TYPE_ARRAY_AS_STRING || nodeStack.top() == &node)
            fail(APPEND_RESULT_DICT_ENTRY_OUTSIDE_ARRAY);
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_DICT_ENTRY, DBUS_TYPE_DICT_ENTRY_AS_STRING, nullptr);
        break;

    case EndDictEntry:
        // Exactly a key and a value
        if (bOpen && nodeStack.top()->signature == DBUS_TYPE_DICT_ENTRY_AS_STRING && fieldCount(*nodeStack.top()) != 2)
            fail(APPEND_RESULT_INVALID_DICT_ENTRY_FIELD_COUNT);
        endContainer(DBUS_TYPE_DICT_ENTRY_AS_STRING);
        break;

    case EndMessage:
        // A container left open never had its contained signature composed, so its event would open it with an
        // empty one and dbus-1 would read a negative length out of that.
        if (layerDepth != 0 || nodeStack.size() > 1)
            fail(APPEND_RESULT_UNCLOSED_CONTAINER);

        // Every deferred event dereferences the message, so there is nothing to send it into if the builder was
        // never handed one. And a stream that failed validation describes a message dbus-1 either refuses or
        // aborts over, so it is dropped rather than sent; the caller learns that from getResult().
        if (message != nullptr && result == APPEND_RESULT_SUCCESS)
            sendMessage(node);

        // The tree has been spent. Dropping it here lets the same builder go on to describe another message, and
        // stops a second EndMessage from appending everything a second time. Nothing was appended eagerly, so this
        // is the only place the tree can be retired without losing part of the message. The result survives it, so
        // that there is still something to read once the tree it came from is gone.
        resetTree();
        break;
    default:
        break;
    }
    return *this;
}

void UDBus::MessageBuilder::closeContainers() const noexcept
{
    // A container always pushes a parent and a child iterator. Fewer than two on the stack means the stream was
    // unbalanced, and end() - 2 would run off the front of the deque.
    if (message->iteratorStack.size() < 2)
        return;

    (message->iteratorStack.end() - 2)->close_container(); // Close parent first
    message->iteratorStack.pop_back(); // Pop child, this will close it too
    if (message->iteratorStack.size() == 1)
        message->iteratorStack.pop_back(); // Pop parent only if it's the last iterator
}

void UDBus::MessageBuilder::endContainer(const char* expected) noexcept
{
    // A stray End* with nothing open stays silently ignored, the way it always was: it produces a correct message,
    // so failing it now would reject streams that work today.
    if (layerDepth == 0 || nodeStack.size() <= 1)
        return;

    // Closing an array with EndStruct skips composing the array's contained signature entirely, and the container
    // then opens with an empty one.
    if (nodeStack.top()->signature != expected)
        fail(APPEND_RESULT_MISMATCHED_CONTAINER);
    endStructure();
}

void UDBus::MessageBuilder::endStructure() noexcept
{
    // Ignore an End* that closes nothing. layerDepth is unsigned, so decrementing it here would wrap around and
    // defer every later append forever, and popping would take the root node off the stack and leave top()
    // dereferencing an empty stack.
    if (layerDepth == 0 || nodeStack.size() <= 1)
        return;

    nodeStack.top()->children.emplace_back(AppendNode
    {
        .children = {},
        .event = [this](const AppendNode&) -> void
        {
            closeContainers();
        },
        .signature = {},
        .bIgnore = true
    });
    nodeStack.pop();
    layerDepth--;
}