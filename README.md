# RY.HPP

Single-header C++17 utilities with no third-party dependencies.

## Usage

Include `ry.hpp` in any source file. Define `RY_IMPL` in exactly one
translation unit and include the header there as well:

```cpp
#define RY_IMPL
#include "ry.hpp"
```

Use the `RY_*` macros at call sites and `ry::` for types (for example,
`ry::u32` and `ry::event_contract_id`). End macro calls with a semicolon.

## Result

Use `ry::result<T>` for a value or a `std::error_code`. No project alias
or conversion table is required. To define a project error domain, put
this in a guarded header, at global scope:

```cpp
#define APP_ERRORS(X) \
    X(invalid_config, 1, "Invalid configuration") \
    X(missing_field,  2, "A required field is missing")

RY_DEFINE_ERRORS(app, error, APP_ERRORS)
#undef APP_ERRORS
```

This defines `enum class app::error : ry::s32`, its category named `"app"`,
and the standard error-code conversion. Use distinct, nonzero values and
string literals. The category is shared across translation units.

```cpp
ry::result<void> validate_config(bool valid, std::error_code io_error)
{
    if (io_error)
        return RY_FAIL(io_error); // Preserves the original value and category.
    if (!valid)
        return RY_FAIL(app::error::invalid_config);
    return RY_OK();
}
```

`if (result)` checks for success. `get_code()` returns an optional
`std::error_code`, empty on success. On failure you can compare
`*result.get_code() == app::error::invalid_config` without formatting text.
`message()` returns an owning string on demand (empty on success).
Only pass a nonzero error to `RY_FAIL`: the macro explicitly selects failure.

`RY_OK(...)` constructs the value in place. `unwrap()` accesses it or throws
`std::bad_optional_access` on failure; use `std::move(result).unwrap()` to
extract a move-only value. For `result<void>`, use `RY_OK()`.
Both `RY_OK` and `RY_FAIL` are brace initializers: use them in a return
statement or to initialize a variable with an explicit result type.

## Logger

Set `RY_LOG_LEVEL_app` to enable the `app` level, or `RY_LOG_LEVEL_ALL` to
enable all levels. `RY_ERR` is always enabled. Set `RY_LOG_PATH` to append
plain-text logs to a file instead of writing to the console.

```cpp
RY_LOG("app", "Loaded " << count << " records");
RY_ERR("Unable to load records");
```

Install a callback to receive enabled logs **instead of** console or file output:

```cpp
RY_LOG_CALLBACK([&queue](bool is_error, std::string_view label, std::string_view message) {
    queue.push(is_error, std::string(label), std::string(message)); // Thread-safe UI queue.
});
// Later, restore the normal console/file output:
RY_LOG_CALLBACK(nullptr);
```

The callback runs synchronously on the logging thread and may be called
concurrently. The label is the level for `RY_LOG` or the function name for
`RY_ERR`; the message has no added prefix, colors, or newline. Copy both views
before queuing them. Replacing or clearing the callback does not wait for
in-flight calls: keep captured objects alive until those calls finish.
Level filtering is unchanged.

## Event bus

```cpp
auto contract = RY_SUBSCRIBE("fetch", [](ry::ptr data) {
    if (data)
        RY_LOG("app", *static_cast<const ry::u32 *>(data));
});

// Member callbacks are also supported:
// auto contract = RY_SUBSCRIBE("fetch", &receiver, &receiver_type::on_fetch);

ry::u32 number = 1339;
RY_PUBLISH("fetch", &number);
RY_PUBLISH("fetch", nullptr);
RY_PUBLISH_ASYNC("fetch", std::make_shared<ry::u32>(number));

RY_UNSUBSCRIBE("fetch", contract);
```

- Event names are ASCII case-insensitive and map to 32-bit IDs. Names with
  the same hash are treated as the same event. Use `RY_HASH_STRING(name)`
  to obtain an ID directly.
- Synchronous publish borrows its payload for the duration of the call.
  Async publish takes a `std::shared_ptr` (or `nullptr`), returns whether the event
  was queued, and keeps the payload alive through dispatch. Do not retain the
  raw pointer received by a callback past dispatch without separate ownership.
- Async events dispatch in queue order to the subscribers present **at
  dispatch time**. The worker drains the queue and joins at shutdown.
- Each dispatch uses a snapshot of the callbacks. Unsubscribing affects later
  snapshots; it does not wait for callbacks in an existing snapshot. Keep
  member receivers and other borrowed callback state alive until those
  dispatches finish, and keep borrowed state out of callbacks that may run
  during process shutdown. Callbacks that can be invoked concurrently must
  synchronize access to shared state.
- A callback exception interrupts that dispatch. Synchronous publish
  propagates it; async publish logs it and the worker continues.

## Modules

```cpp
class config : public RY_MODULE
{
public:
    config() { register_update_thread_ = true; }

private:
    void update() override
    {
        // Do one unit of work, then return so the worker can observe a stop request.
    }
};

int main()
{
    config module;
    RY_MODULE_START_ALL;
    // Run the application.
    RY_MODULE_STOP_ALL;
}
```

Construct and destroy modules and call `start()`, `stop()` and the
`RY_MODULE_*_ALL` macros on the same control thread. Stop a running module
**before** destroying it; `stop()` joins its worker. A worker can call
`request_stop()` to request exit without joining itself. The control thread
must still call `stop()` before restarting or destroying that module.
`RY_MODULE_RESTART_ALL` stops all modules before starting any again.

## Smoke test

```sh
c++ -std=c++17 -pthread tests/smoke.cpp tests/impl.cpp -o /tmp/ry-smoke
/tmp/ry-smoke
```
