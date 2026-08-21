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
    // The nodes own every value that was streamed into them, so dropping the tree drops that storage with it
    node = AppendNode{};
    nodeStack = {};
    layerDepth = 0;
    nodeStack.push(&node);
}

void UDBus::MessageBuilder::pushEvent(std::function<void(AppendNode&)> f, const char* signature) const noexcept
{
    // Below the root every append has to wait for its container to be opened, so it becomes a node. At the root
    // there is no container and nothing to wait for, so it runs on the spot.
    if (layerDepth > 0)
    {
        nodeStack.top()->children.emplace_back(AppendNode{
            .children = {},
            .event = std::move(f),
            .signature = signature
        });
    }
    else
        f(*nodeStack.top());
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
    if (node.bIgnore && node.signature.empty())
        return;

    // Append the type to the signature, except for structs where the actual signatures are wrapped in () or for dict
    // entries where they are wrapped in {}
    if (node.signature == DBUS_TYPE_STRUCT_AS_STRING)
        signature += DBUS_STRUCT_BEGIN_CHAR_AS_STRING;
    else if (node.signature == DBUS_TYPE_DICT_ENTRY_AS_STRING)
        signature += DBUS_DICT_ENTRY_BEGIN_CHAR_AS_STRING;
    else
        signature += node.signature;

    // Variants need to get their own inner signature at any level
    for (auto& a : node.children)
        getSignature(a, node.signature == DBUS_TYPE_VARIANT_AS_STRING ? node.innerSignature : signature);

    // Close the signature string
    if (node.signature == DBUS_TYPE_STRUCT_AS_STRING)
        signature += DBUS_STRUCT_END_CHAR_AS_STRING;
    else if (node.signature == DBUS_TYPE_DICT_ENTRY_AS_STRING)
        signature += DBUS_DICT_ENTRY_END_CHAR_AS_STRING;
    else if (node.signature == DBUS_TYPE_ARRAY_AS_STRING)
        signature += node.innerSignature;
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

    switch (op)
    {
    case BeginStruct:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_STRUCT, DBUS_TYPE_STRUCT_AS_STRING, nullptr);
        break;
    case EndStruct:
        endStructure();
        break;

    case BeginVariant:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_VARIANT, DBUS_TYPE_VARIANT_AS_STRING, n.innerSignature.c_str());
        break;
    case EndVariant:
        for (auto& a : nodeStack.top()->children)
            getSignature(a, nodeStack.top()->innerSignature);
        endStructure();
        break;

    case BeginArray:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_ARRAY, DBUS_TYPE_ARRAY_AS_STRING, n.innerSignature.c_str());
        break;
    case Next:
        nodeStack.top()->innerSignature.clear();
        break;
    case EndArray:
        for (auto& a : nodeStack.top()->children)
            getSignature(a, nodeStack.top()->innerSignature);
        endStructure();
        break;


    case BeginDictEntry:
        BEGIN_GENERIC_STRUCTURE(DBUS_TYPE_DICT_ENTRY, DBUS_TYPE_DICT_ENTRY_AS_STRING, nullptr);
        break;

    case EndDictEntry:
        endStructure();
        break;

    case EndMessage:
        // Every deferred event dereferences the message, so there is nothing to send it into if the builder was
        // never handed one.
        if (message != nullptr)
            sendMessage(node);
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