#include <ranges>
#include "DBusUtils.hpp"

void UDBus::Message::setUserPointer(void* ptr) noexcept
{
    userPointer = ptr;
}

UDBus::Message::~Message() noexcept
{
    unref();
}

UDBus::Message::Message(Message&& other) noexcept
{
    message = other.message;
    iteratorStack = std::move(other.iteratorStack);
    variantStack = std::move(other.variantStack);
    userPointer = other.userPointer;
    bInitialGet = other.bInitialGet;
    other.message = nullptr;
}

UDBus::Message& UDBus::Message::operator=(Message&& other) noexcept
{
    if (this != &other)
    {
        unref();
        message = other.message;
        iteratorStack = std::move(other.iteratorStack);
        variantStack = std::move(other.variantStack);
        userPointer = other.userPointer;
        bInitialGet = other.bInitialGet;
        other.message = nullptr;
    }
    return *this;
}

DBusMessage* UDBus::Message::get() const noexcept
{
    return message;
}

DBusMessage** UDBus::Message::getMessagePointer() noexcept
{
    return &message;
}

// Every function below that assigns a new DBusMessage* to this wrapper acquires the new message first, then drops
// the reference to the old one, and only then stores it. Releasing first would leak the previously held message
// (these setters may be called on an already populated wrapper) and would break the self-referential cases such as
// msg.ref(msg) or msg.new_method_return(msg), where the old message is also the source of the new one.
void UDBus::Message::new_method_call(const char* bus_name, const char* path, const char* interface, const char* func) noexcept
{
    auto* tmp = dbus_message_new_method_call(bus_name, path, interface, func);
    unref();
    message = tmp;
}

void UDBus::Message::new_1(const int messageType) noexcept
{
    auto* tmp = dbus_message_new(messageType);
    unref();
    message = tmp;
}

void UDBus::Message::new_method_return(UDBus::Message& method_call) noexcept
{
    ;
    auto* tmp = dbus_message_new_method_return(*method_call.getMessagePointer());
    unref();
    message = tmp;
}

void UDBus::Message::new_method_return(DBusMessage* method_call) noexcept
{
    auto* tmp = dbus_message_new_method_return(method_call);
    unref();
    message = tmp;
}

UDBus::Message UDBus::Message::new_method_return_s(UDBus::Message& method_call) noexcept
{
    return UDBus::Message(dbus_message_new_method_return(*method_call.getMessagePointer()));
}

UDBus::Message UDBus::Message::new_method_return_s(DBusMessage* method_call) noexcept
{
    return UDBus::Message(dbus_message_new_method_return(method_call));
}

void UDBus::Message::new_signal(const char* path, const char* interface, const char* name) noexcept
{
    auto* tmp = dbus_message_new_signal(path, interface, name);
    unref();
    message = tmp;
}

void UDBus::Message::new_error(UDBus::Message& reply_to, const char* error_name, const char* error_message) noexcept
{
    auto* tmp = dbus_message_new_error(*reply_to.getMessagePointer(), error_name, error_message);
    unref();
    message = tmp;
}

void UDBus::Message::new_error_raw(DBusMessage* reply_to, const char* error_name, const char* error_message) noexcept
{
    auto* tmp = dbus_message_new_error(reply_to, error_name, error_message);
    unref();
    message = tmp;
}

void UDBus::Message::copy(UDBus::Message& reply_to) noexcept
{
    auto* tmp = dbus_message_copy(*reply_to.getMessagePointer());
    unref();
    message = tmp;
}

void UDBus::Message::copy(const DBusMessage* reply_to) noexcept
{
    auto* tmp = dbus_message_copy(reply_to);
    unref();
    message = tmp;
}

void UDBus::Message::ref(UDBus::Message& reply_to) noexcept
{
    auto* tmp = dbus_message_ref(*reply_to.getMessagePointer());
    unref();
    message = tmp;
}

void UDBus::Message::ref(DBusMessage* reply_to) noexcept
{
    auto* tmp = dbus_message_ref(reply_to);
    unref();
    message = tmp;
}

void UDBus::Message::demarshal(const char* str, const int len, DBusError* error) noexcept
{
    auto* tmp = dbus_message_demarshal(str, len, error);
    unref();
    message = tmp;
}

UDBus::Message::operator DBusMessage*() const noexcept
{
    return message;
}

void UDBus::Message::pending_call_steal_reply(DBusPendingCall* pending) noexcept
{
    auto* tmp = dbus_pending_call_steal_reply(pending);
    unref();
    message = tmp;
}

UDBus::Message::Message(DBusMessage* msg) noexcept
{
    message = msg;
}

int UDBus::Message::get_type() const noexcept
{
    return dbus_message_get_type(message);
}

const char* UDBus::Message::get_error_name() const noexcept
{
    return dbus_message_get_error_name(message);
}

udbus_bool_t UDBus::Message::set_error_name(const char* name) const noexcept
{
    return dbus_message_set_error_name(message, name);
}

const char* UDBus::Message::get_interface() const noexcept
{
    return dbus_message_get_interface(message);
}

udbus_bool_t UDBus::Message::has_interface(const char* interface) const noexcept
{
    return dbus_message_has_interface(message, interface);
}

udbus_bool_t UDBus::Message::set_interface(const char* interface) const noexcept
{
    return dbus_message_set_interface(message, interface);
}

const char* UDBus::Message::get_member() const noexcept
{
    return dbus_message_get_member(message);
}

udbus_bool_t UDBus::Message::has_member(const char* member) const noexcept
{
    return dbus_message_has_member(message, member);
}

udbus_bool_t UDBus::Message::set_member(const char* member) const noexcept
{
    return dbus_message_set_member(message, member);
}

const char* UDBus::Message::get_path() const noexcept
{
    return dbus_message_get_path(message);
}

udbus_bool_t UDBus::Message::has_path(const char* path) const noexcept
{
    return dbus_message_has_path(message, path);
}

udbus_bool_t UDBus::Message::set_path(const char* object_path) const noexcept
{
    return dbus_message_set_path(message, object_path);
}

const char* UDBus::Message::get_sender() const noexcept
{
    return dbus_message_get_sender(message);
}

udbus_bool_t UDBus::Message::has_sender(const char* sender) const noexcept
{
    return dbus_message_has_sender(message, sender);
}

udbus_bool_t UDBus::Message::set_sender(const char* sender) const noexcept
{
    return dbus_message_set_sender(message, sender);
}

const char* UDBus::Message::get_destination() const noexcept
{
    return dbus_message_get_destination(message);
}

udbus_bool_t UDBus::Message::set_destination(const char* destination) const noexcept
{
    return dbus_message_set_destination(message, destination);
}

const char* UDBus::Message::get_signature() const noexcept
{
    return dbus_message_get_signature(message);
}

udbus_bool_t UDBus::Message::has_signature(const char* signature) const noexcept
{
    return dbus_message_has_signature(message, signature);
}

void UDBus::Message::set_no_reply(const dbus_bool_t no_reply) const noexcept
{
    dbus_message_set_no_reply(message, no_reply);
}

udbus_bool_t UDBus::Message::get_no_reply() const noexcept
{
    return dbus_message_get_no_reply(message);
}

void UDBus::Message::unref() noexcept
{
    if (message != nullptr)
        dbus_message_unref(message);
    message = nullptr;
}

udbus_bool_t UDBus::Message::is_method_call(const char* iface, const char* method) const noexcept
{
    return dbus_message_is_method_call(message, iface, method);
}

udbus_bool_t UDBus::Message::is_valid() const noexcept
{
    return message != nullptr;
}

udbus_bool_t UDBus::Message::is_signal(const char* iface, const char* method) const noexcept
{
    return dbus_message_is_signal(message, iface, method);
}
