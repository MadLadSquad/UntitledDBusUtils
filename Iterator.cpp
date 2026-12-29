#include "DBusUtils.hpp"

UDBus::Iterator::~Iterator()
{
    close_container();
}

UDBus::Iterator::Iterator(Iterator&& other) noexcept
{
    iteratorType = other.iteratorType;
    iterator = other.iterator;
    inner = other.inner;
    // Neutralise the source so its destructor's close_container() becomes a no-op and does not close the container
    // now owned by this iterator.
    other.iteratorType = EMPTY;
    other.inner = nullptr;
}

UDBus::Iterator& UDBus::Iterator::operator=(Iterator&& other) noexcept
{
    if (this != &other)
    {
        close_container();
        iteratorType = other.iteratorType;
        iterator = other.iterator;
        inner = other.inner;
        other.iteratorType = EMPTY;
        other.inner = nullptr;
    }
    return *this;
}

UDBus::Iterator::operator DBusMessageIter*() noexcept
{
    return &iterator;
}

UDBus::Iterator::Iterator(UDBus::Message& message, const int type, const char* contained_signature, UDBus::Iterator& it, const bool bInit) noexcept
{
    setAppend(message, type, contained_signature, it, bInit);
}

bool UDBus::Iterator::append_basic(const int type, const void* value) noexcept
{
    return dbus_message_iter_append_basic(&iterator, type, value);
}

bool UDBus::Iterator::append_fixed_array(const int element_type, const void* value, const int n_elements) noexcept
{
    return dbus_message_iter_append_fixed_array(&iterator, element_type, value, n_elements);
}

void UDBus::Iterator::close_container() noexcept
{
    if (inner != nullptr && iteratorType == APPEND_ITERATOR)
        dbus_message_iter_close_container(&iterator, &inner->iterator);
    inner = nullptr;
    iteratorType = EMPTY;
}

// These three reach through inner, which is only set once a container has been opened or a sub-iterator handed in.
// An Iterator that never got one is the common case for anyone driving the low level API by hand, and dereferencing
// a null inner to form the argument crashes before dbus-1 ever sees the call. There is nothing to abandon or recurse
// into without a sub-iterator, so the guarded case is a no-op, exactly as it already is in close_container.
void UDBus::Iterator::abandon_container() noexcept
{
    if (inner == nullptr)
        return;
    dbus_message_iter_abandon_container(&iterator, &inner->iterator);
}

void UDBus::Iterator::abandon_container_if_open() noexcept
{
    if (inner == nullptr)
        return;
    dbus_message_iter_abandon_container_if_open(&iterator, &inner->iterator);
}

bool UDBus::Iterator::has_next() noexcept
{
    return dbus_message_iter_has_next(&iterator);
}

bool UDBus::Iterator::next() noexcept
{
    return dbus_message_iter_next(&iterator);
}

char* UDBus::Iterator::get_signature() noexcept
{
    return dbus_message_iter_get_signature(&iterator);
}

void UDBus::Iterator::setAppend(UDBus::Message& message, const int type, const char* contained_signature, UDBus::Iterator& it, const bool bInit) noexcept
{
    iteratorType = APPEND_ITERATOR;
    inner = &it;
    if (bInit)
        dbus_message_iter_init_append(message, &iterator);
    if (inner != nullptr)
        dbus_message_iter_open_container(&iterator, type, contained_signature, &inner->iterator);
}

int UDBus::Iterator::get_arg_type() noexcept
{
    return dbus_message_iter_get_arg_type(&iterator);
}

int UDBus::Iterator::get_element_type() noexcept
{
    return dbus_message_iter_get_element_type(&iterator);
}

void UDBus::Iterator::recurse() noexcept
{
    if (inner == nullptr)
        return;
    dbus_message_iter_recurse(&iterator, &inner->iterator);
}

void UDBus::Iterator::get_basic(void *value) noexcept
{
    dbus_message_iter_get_basic(&iterator, value);
}

int UDBus::Iterator::get_element_count() noexcept
{
    return dbus_message_iter_get_element_count(&iterator);
}

void UDBus::Iterator::get_fixed_array(void* value, int* n_elements) noexcept
{
    dbus_message_iter_get_fixed_array(&iterator, value, n_elements);
}

bool UDBus::Iterator::setGet(UDBus::Message& message, Iterator* it, const bool bInit) noexcept
{
    iteratorType = GET_ITERATOR;
    inner = it;
    if (bInit)
        // Returns FALSE when the message has no arguments, in which case the iterator is not initialised at all
        return dbus_message_iter_init(message, &iterator);
    if (it != nullptr)
        recurse();
    return true;
}
