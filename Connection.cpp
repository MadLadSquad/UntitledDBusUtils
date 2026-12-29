#include "DBusUtils.hpp"

UDBus::Connection::~Connection() noexcept
{
    unref();
}

UDBus::Connection::Connection(Connection&& other) noexcept
{
    connection = other.connection;
    bPrivate = other.bPrivate;
    other.connection = nullptr;
    other.bPrivate = false;
}

UDBus::Connection& UDBus::Connection::operator=(Connection&& other) noexcept
{
    if (this != &other)
    {
        unref();
        connection = other.connection;
        bPrivate = other.bPrivate;
        other.connection = nullptr;
        other.bPrivate = false;
    }
    return *this;
}

UDBus::Connection::operator DBusConnection*() const noexcept
{
    return connection;
}

void UDBus::Connection::unref() noexcept
{
    if (connection != nullptr)
    {
        // Private connections must be closed before their final reference is dropped; shared connections
        // (from dbus_bus_get) must not be closed, only unref'd.
        if (bPrivate)
            dbus_connection_close(connection);
        dbus_connection_unref(connection);
    }
    connection = nullptr;
    bPrivate = false;
}

void UDBus::Connection::close() const noexcept
{
    dbus_connection_close(connection);
}

// As with Message, each of these acquires the new connection first and only then releases the one previously held,
// so that re-using a populated wrapper does not leak and so that self-referential calls such as conn.ref(conn) stay
// valid. unref() resets bPrivate, so the flag is assigned after it runs.
void UDBus::Connection::bus_get(const DBusBusType type, UDBus::Error& error) noexcept
{
    auto* tmp = dbus_bus_get(type, error);
    unref();
    connection = tmp;
    bPrivate = false;
}

void UDBus::Connection::bus_get_private(const DBusBusType type, UDBus::Error& error) noexcept
{
    auto* tmp = dbus_bus_get_private(type, error);
    unref();
    connection = tmp;
    bPrivate = true;
}

void UDBus::Connection::open(const char* address, UDBus::Error& error) noexcept
{
    auto* tmp = dbus_connection_open(address, error);
    unref();
    connection = tmp;
    bPrivate = false;
}

void UDBus::Connection::open_private(const char* address, UDBus::Error& error) noexcept
{
    auto* tmp = dbus_connection_open_private(address, error);
    unref();
    connection = tmp;
    bPrivate = true;
}

void UDBus::Connection::ref(const UDBus::Connection& conn) noexcept
{
    // A ref is an additional shared reference, not ownership of the private connection, so it is only unref'd.
    auto* tmp = dbus_connection_ref(conn);
    unref();
    connection = tmp;
    bPrivate = false;
}

void UDBus::Connection::ref(DBusConnection* conn) noexcept
{
    auto* tmp = dbus_connection_ref(conn);
    unref();
    connection = tmp;
    bPrivate = false;
}

UDBus::Connection::Connection(DBusConnection* conn) noexcept
{
    connection = conn;
}

void UDBus::Connection::flush() const noexcept
{
    dbus_connection_flush(connection);
}

udbus_bool_t UDBus::Connection::send(UDBus::Message& message, dbus_uint32_t* client_serial) const noexcept
{
    return dbus_connection_send(connection, message, client_serial);
}

udbus_bool_t UDBus::Connection::send_with_reply(UDBus::Message& message, UDBus::PendingCall& pending_return, const int timeout_milliseconds) const noexcept
{
    return dbus_connection_send_with_reply(connection, message, pending_return, timeout_milliseconds);
}

UDBus::Message UDBus::Connection::send_with_reply_and_block(UDBus::Message& message, const int timeout_milliseconds, UDBus::Error& error) const noexcept
{
    return Message(dbus_connection_send_with_reply_and_block(connection, message, timeout_milliseconds, error));
}

void UDBus::Connection::set_exit_on_disconnect(const dbus_bool_t exit_on_disconnect) const noexcept
{
    dbus_connection_set_exit_on_disconnect(connection, exit_on_disconnect);
}

void UDBus::Connection::bus_add_match(const char* rule, Error& error) const noexcept
{
    dbus_bus_add_match(connection, rule, error);
}

void UDBus::Connection::bus_remove_match(const char* rule, Error& error) const noexcept
{
    dbus_bus_remove_match(connection, rule, error);
}

udbus_bool_t UDBus::Connection::bus_register(Error& error) const noexcept
{
    return dbus_bus_register(connection, error);
}

udbus_bool_t UDBus::Connection::bus_set_unique_name(const char* unique_name) const noexcept
{
    return dbus_bus_set_unique_name(connection, unique_name);
}

const char* UDBus::Connection::bus_get_unique_name() const noexcept
{
    return dbus_bus_get_unique_name(connection);
}

unsigned long UDBus::Connection::bus_get_unix_user(const char* name, Error& error) const noexcept
{
    return dbus_bus_get_unix_user(connection, name, error);
}

char* UDBus::Connection::bus_get_id(Error& error) const noexcept
{
    return dbus_bus_get_id(connection, error);
}

udbus_bool_t UDBus::Connection::get_is_connected() const noexcept
{
    return dbus_connection_get_is_connected(connection);
}

int UDBus::Connection::request_name(const char* name, const unsigned int flags, UDBus::Error& error) const noexcept
{
    return dbus_bus_request_name(connection, name, flags, error);
}

int UDBus::Connection::release_name(const char* name, Error& error) const noexcept
{
    return dbus_bus_release_name(connection, name, error);
}

udbus_bool_t UDBus::Connection::bus_start_service_by_name(const char* name, dbus_uint32_t flags, dbus_uint32_t* reply, Error& error) const noexcept
{
    return dbus_bus_start_service_by_name(connection, name, flags, reply, error);
}

udbus_bool_t UDBus::Connection::bus_name_has_owner(const char* name, Error& error) const noexcept
{
    return dbus_bus_name_has_owner(connection, name, error);
}

udbus_bool_t UDBus::Connection::read_write(const int timeout_milliseconds) const noexcept
{
    return dbus_connection_read_write(connection, timeout_milliseconds);
}

udbus_bool_t UDBus::Connection::read_write_dispatch(const int timeout_milliseconds) const noexcept
{
    return dbus_connection_read_write_dispatch(connection, timeout_milliseconds);
}

UDBus::Message UDBus::Connection::pop_message() const noexcept
{
    return Message(dbus_connection_pop_message(connection));
}

