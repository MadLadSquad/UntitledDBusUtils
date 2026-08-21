#include "DBusUtils.hpp"

UDBus::PendingCall::operator DBusPendingCall*() const noexcept
{
    return pending;
}

// Acquire the new pending call before releasing the one previously held, so that re-using a populated wrapper does
// not leak and so that a self-referential p.ref(p) stays valid.
void UDBus::PendingCall::ref(DBusPendingCall* p) noexcept
{
    auto* tmp = dbus_pending_call_ref(p);
    unref();
    pending = tmp;
}

void UDBus::PendingCall::ref(const UDBus::PendingCall& p) noexcept
{
    auto* tmp = dbus_pending_call_ref(p);
    unref();
    pending = tmp;
}

void UDBus::PendingCall::unref() noexcept
{
    if (pending != nullptr)
        dbus_pending_call_unref(pending);
    pending = nullptr;
}

udbus_bool_t UDBus::PendingCall::set_notify(const DBusPendingCallNotifyFunction function, void* user_data, const DBusFreeFunction free_user_data) const noexcept
{
    return dbus_pending_call_set_notify(pending, function, user_data, free_user_data);
}

void UDBus::PendingCall::cancel() const noexcept
{
    dbus_pending_call_cancel(pending);
}

udbus_bool_t UDBus::PendingCall::get_completed() const noexcept
{
    return dbus_pending_call_get_completed(pending);
}

void UDBus::PendingCall::block() const noexcept
{
    dbus_pending_call_block(pending);
}

udbus_bool_t UDBus::PendingCall::set_data(const dbus_int32_t slot, void* data, const DBusFreeFunction free_data_func) const noexcept
{
    return dbus_pending_call_set_data(pending, slot, data, free_data_func);
}

void* UDBus::PendingCall::get_data(const dbus_int32_t slot) const noexcept
{
    return dbus_pending_call_get_data(pending, slot);
}

UDBus::PendingCall::~PendingCall() noexcept
{
    unref();
}

UDBus::PendingCall::PendingCall(PendingCall&& other) noexcept
{
    pending = other.pending;
    other.pending = nullptr;
}

UDBus::PendingCall& UDBus::PendingCall::operator=(PendingCall&& other) noexcept
{
    if (this != &other)
    {
        unref();
        pending = other.pending;
        other.pending = nullptr;
    }
    return *this;
}

UDBus::PendingCall::operator DBusPendingCall**() noexcept
{
    return &pending;
}
