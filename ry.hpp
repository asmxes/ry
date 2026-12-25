#ifndef RY_HPP
#define RY_HPP

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ry
{
using s8 = std::int8_t;
using u8 = std::uint8_t;
using s16 = std::int16_t;
using u16 = std::uint16_t;
using s32 = std::int32_t;
using u32 = std::uint32_t;
using s64 = std::int64_t;
using u64 = std::uint64_t;
using f32 = float;
using f64 = double;
using ptr = void *;

// RESULT ----------

namespace detail
{
struct result_ok_tag {};
struct result_error_tag {};
struct result_void_value {};
}

template <typename T>
class [[nodiscard]] result
{
    using stored_type = std::conditional_t<std::is_void_v<T>, detail::result_void_value, T>;

public:
    template <typename... Args,
              std::enable_if_t<std::is_constructible_v<stored_type, Args...>, s32> = 0>
    result(detail::result_ok_tag, Args &&...args)
        noexcept(std::is_nothrow_constructible_v<stored_type, Args...>)
        : value_(std::in_place, std::forward<Args>(args)...)
    {
    }

    result(detail::result_error_tag, std::error_code code) noexcept : code_(code) {}

    constexpr bool success() const noexcept { return value_.has_value(); }
    constexpr bool error() const noexcept { return !success(); }
    constexpr explicit operator bool() const noexcept { return success(); }

    std::optional<std::error_code> get_code() const noexcept
    {
        return success() ? std::nullopt : std::optional<std::error_code>(code_);
    }

    std::string message() const
    {
        return error() ? code_.message() : std::string{};
    }

    constexpr decltype(auto) unwrap() &
    {
        if constexpr (std::is_void_v<T>)
            (void)value_.value();
        else
            return value_.value();
    }

    constexpr decltype(auto) unwrap() const &
    {
        if constexpr (std::is_void_v<T>)
            (void)value_.value();
        else
            return value_.value();
    }

    constexpr decltype(auto) unwrap() &&
    {
        if constexpr (std::is_void_v<T>)
            (void)value_.value();
        else
            return std::move(value_).value();
    }

    constexpr decltype(auto) unwrap() const &&
    {
        if constexpr (std::is_void_v<T>)
            (void)value_.value();
        else
            return std::move(value_).value();
    }

private:
    std::optional<stored_type> value_;
    std::error_code code_;
};

// LOG ----------

using log_callback = std::function<void(bool is_error, std::string_view label, std::string_view message)>;
void set_log_callback(log_callback callback);

namespace detail
{
bool log_enabled(std::string_view level);
void write_log(bool is_error, std::string_view label, std::string_view message);
}

// HASH ----------

constexpr u32 hash_string(std::string_view text) noexcept
{
    u32 hash = 0x811c9dc5u;
    for (unsigned char byte : text)
    {
        if (byte >= 0x41u && byte <= 0x5au)
            byte += 0x20u;

        hash = (hash ^ byte) * 16777619u;
    }
    return hash;
}

// EVENT ----------

using event_id = u32;
using event_contract_id = u64;

class event_manager
{
public:
    using callback = std::function<void(ptr)>;

    static event_manager &get_singleton();

    event_contract_id subscribe(event_id id, callback function);

    template <typename O, typename F>
    event_contract_id subscribe(event_id id, O *object, F function)
    {
        return subscribe(id, [object, function](ptr data)
                         { std::invoke(function, object, data); });
    }

    void unsubscribe(event_id id, event_contract_id contract_id);
    void publish(event_id id, ptr data = nullptr);
    bool publish_async(event_id id, std::shared_ptr<void> data = {});

private:
    struct subscriber
    {
        event_contract_id id;
        std::shared_ptr<const callback> function;
    };

    using subscriber_list = std::vector<subscriber>;

    struct queued_event
    {
        event_id id;
        std::shared_ptr<void> data;
    };

    event_manager();
    ~event_manager();
    void async_publisher();

    std::mutex subscribers_mutex_;
    std::unordered_map<event_id, std::shared_ptr<const subscriber_list>> subscribers_;
    event_contract_id next_contract_id_ = 1;

    std::mutex queue_mutex_;
    std::condition_variable queue_ready_;
    std::queue<queued_event> async_events_;
    bool stopping_ = false;
    std::thread worker_;
};

// MODULE ----------

class module
{
public:
    virtual std::string get_name();
    virtual void start();
    virtual void stop();

    bool is_running() const noexcept;
    void request_stop() noexcept;

    static void start_all();
    static void stop_all();
    static void restart_all();

protected:
    module();
    virtual ~module();

    bool register_update_thread_ = false;

    bool stop_requested() const noexcept;
    virtual void thread_exec();
    virtual void update() = 0;

private:
    static std::vector<module *> &all_modules();

    std::atomic<bool> exit_requested_{false};
    std::atomic<bool> running_{false};
    std::thread thread_;
};
}

// Expand at global scope in a guarded project header.
#define RY_DETAIL_ERROR_ENUM(item, number, text) item = number,
#define RY_DETAIL_ERROR_CASE(item, number, text) \
    case enum_type::item: static_assert(number != 0, "Error codes must be nonzero"); return text;

#define RY_DEFINE_ERRORS(domain, type, list)                                      \
    namespace domain {                                                            \
    enum class type : ::ry::s32 { list(RY_DETAIL_ERROR_ENUM) };                    \
    inline constexpr ::std::string_view error_message(type code) noexcept          \
    {                                                                             \
        using enum_type = type;                                                   \
        switch (code) { list(RY_DETAIL_ERROR_CASE) }                               \
        return "Unknown " #domain " error";                                       \
    }                                                                             \
    inline ::std::error_code make_error_code(type code) noexcept                   \
    {                                                                             \
        struct category final : ::std::error_category                             \
        {                                                                         \
            const char *name() const noexcept override { return #domain; }         \
            ::std::string message(int value) const override                       \
            { return ::std::string(error_message(static_cast<type>(value))); }     \
        };                                                                        \
        static const category instance;                                           \
        return {static_cast<int>(code), instance};                                \
    }                                                                             \
    }                                                                             \
    template <> struct std::is_error_code_enum<::domain::type> : std::true_type {};

#define RY_OK(...) {::ry::detail::result_ok_tag{}, __VA_ARGS__}
#define RY_FAIL(code) {::ry::detail::result_error_tag{}, (code)}

#define RY_LOG_CALLBACK(...) (::ry::set_log_callback(__VA_ARGS__))

#define RY_LOG_COLOR_RESET "\033[0m"
#define RY_LOG_COLOR_RED "\033[31m"
#define RY_LOG_COLOR_GREEN "\033[32m"
#define RY_LOG_COLOR_YELLOW "\033[33m"
#define RY_LOG_COLOR_BLUE "\033[34m"
#define RY_LOG_COLOR_MAGENTA "\033[35m"
#define RY_LOG_COLOR_CYAN "\033[36m"

#define RY_LOG(level, message)                                                      \
    do                                                                             \
    {                                                                              \
        const auto &ry_log_level_ = (level);                                        \
        if (::ry::detail::log_enabled(ry_log_level_))                               \
        {                                                                          \
            std::ostringstream ry_log_stream_;                                     \
            ry_log_stream_ << message;                                             \
            ::ry::detail::write_log(false, ry_log_level_, ry_log_stream_.str());     \
        }                                                                          \
    } while (false)

#define RY_ERR(message)                                                            \
    do                                                                             \
    {                                                                              \
        std::ostringstream ry_log_stream_;                                         \
        ry_log_stream_ << message;                                                 \
        ::ry::detail::write_log(true, __func__, ry_log_stream_.str());               \
    } while (false)

#define RY_HASH_STRING(text) (::ry::hash_string(text))
#define RY_SUBSCRIBE(event_name, ...) \
    (::ry::event_manager::get_singleton().subscribe(RY_HASH_STRING(event_name), __VA_ARGS__))
#define RY_UNSUBSCRIBE(event_name, contract_id) \
    (::ry::event_manager::get_singleton().unsubscribe(RY_HASH_STRING(event_name), (contract_id)))
#define RY_PUBLISH(event_name, data) \
    (::ry::event_manager::get_singleton().publish(RY_HASH_STRING(event_name), (data)))
#define RY_PUBLISH_ASYNC(event_name, data) \
    (::ry::event_manager::get_singleton().publish_async(RY_HASH_STRING(event_name), (data)))

#define RY_MODULE ::ry::module
#define RY_MODULE_START_ALL (::ry::module::start_all())
#define RY_MODULE_STOP_ALL (::ry::module::stop_all())
#define RY_MODULE_RESTART_ALL (::ry::module::restart_all())

#endif // RY_HPP

// Keep the implementation outside the declaration guard so RY_IMPL can be
// defined after an earlier (possibly transitive) include in this file.
#if defined(RY_IMPL) && !defined(RY_HPP_IMPLEMENTED)
#define RY_HPP_IMPLEMENTED

#include <algorithm>
#include <exception>
#include <fstream>
#include <iostream>

namespace ry
{
namespace detail
{
namespace
{
struct log_sink
{
    std::mutex mutex;
    std::ofstream file;
    std::shared_ptr<const log_callback> callback;
};

log_sink &get_log_sink()
{
    static log_sink sink;
    return sink;
}
}

bool log_enabled(std::string_view level)
{
    if (std::getenv("RY_LOG_LEVEL_ALL"))
        return true;

    std::string key = "RY_LOG_LEVEL_";
    key += level;
    return std::getenv(key.c_str()) != nullptr;
}

void write_log(bool is_error, std::string_view label, std::string_view message)
{
    auto &sink = get_log_sink();
    std::unique_lock<std::mutex> lock(sink.mutex);
    if (auto callback = sink.callback)
    {
        lock.unlock();
        (*callback)(is_error, label, message);
        return;
    }

    if (!sink.file.is_open())
    {
        if (const char *path = std::getenv("RY_LOG_PATH"))
            sink.file.open(path, std::ios::app);
    }

    const bool to_file = sink.file.is_open();
    auto &out = to_file ? static_cast<std::ostream &>(sink.file)
                        : (is_error ? std::cerr : std::cout);

    if (!to_file)
        out << (is_error ? RY_LOG_COLOR_RED : RY_LOG_COLOR_CYAN);
    out << (is_error ? "✘" : "●") << " [ " << label << " ] » ";
    if (!to_file)
        out << RY_LOG_COLOR_RESET;
    out << message << std::endl;
}
}

void set_log_callback(log_callback callback)
{
    std::shared_ptr<const log_callback> next;
    if (callback)
        next = std::make_shared<const log_callback>(std::move(callback));

    auto &sink = detail::get_log_sink();
    const std::lock_guard<std::mutex> lock(sink.mutex);
    sink.callback.swap(next); // Destroy the previous callback after unlocking.
}

event_manager::event_manager()
{
    // Keep the log sink alive until after the async worker has stopped.
    (void)detail::get_log_sink();
}

event_manager::~event_manager()
{
    {
        const std::lock_guard<std::mutex> lock(queue_mutex_);
        stopping_ = true;
    }
    queue_ready_.notify_one();
    if (worker_.joinable())
        worker_.join();
}

event_manager &event_manager::get_singleton()
{
    static event_manager manager;
    return manager;
}

event_contract_id event_manager::subscribe(event_id id, callback function)
{
    if (!function)
        return 0;

    auto entry = std::make_shared<const callback>(std::move(function));
    const std::lock_guard<std::mutex> lock(subscribers_mutex_);
    const auto found = subscribers_.find(id);
    auto next = found == subscribers_.end() ? std::make_shared<subscriber_list>()
                                            : std::make_shared<subscriber_list>(*found->second);
    const auto contract_id = next_contract_id_;
    next->push_back({contract_id, entry});
    if (found == subscribers_.end())
        subscribers_.emplace(id, std::move(next));
    else
        found->second = std::move(next);
    ++next_contract_id_;
    return contract_id;
}

void event_manager::unsubscribe(event_id id, event_contract_id contract_id)
{
    // Release removed callbacks outside the lock, including their captures.
    std::shared_ptr<const subscriber_list> previous;
    const std::lock_guard<std::mutex> lock(subscribers_mutex_);
    const auto found = subscribers_.find(id);
    if (found == subscribers_.end())
        return;

    const auto &list = *found->second;
    const auto it = std::find_if(list.begin(), list.end(), [contract_id](const subscriber &entry)
                                 { return entry.id == contract_id; });
    if (it == list.end())
        return;

    if (list.size() == 1)
    {
        previous = std::move(found->second);
        subscribers_.erase(found);
    }
    else
    {
        auto next = std::make_shared<subscriber_list>();
        next->reserve(list.size() - 1);
        next->insert(next->end(), list.begin(), it);
        next->insert(next->end(), it + 1, list.end());
        previous = std::exchange(found->second, std::move(next));
    }
}

void event_manager::publish(event_id id, ptr data)
{
    // Keep the dispatch snapshot valid even if a callback changes subscriptions.
    std::shared_ptr<const subscriber_list> snapshot;
    {
        const std::lock_guard<std::mutex> lock(subscribers_mutex_);
        const auto found = subscribers_.find(id);
        if (found != subscribers_.end())
            snapshot = found->second;
    }

    if (snapshot)
    {
        for (const auto &entry : *snapshot)
            (*entry.function)(data);
    }
}

bool event_manager::publish_async(event_id id, std::shared_ptr<void> data)
{
    {
        const std::lock_guard<std::mutex> lock(queue_mutex_);
        if (stopping_)
            return false;
        if (!worker_.joinable())
            worker_ = std::thread(&event_manager::async_publisher, this);

        async_events_.push({id, data});
    }
    queue_ready_.notify_one();
    return true;
}

void event_manager::async_publisher()
{
    for (;;)
    {
        queued_event event;
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            queue_ready_.wait(lock, [this] { return stopping_ || !async_events_.empty(); });
            if (async_events_.empty())
                return;

            event = std::move(async_events_.front());
            async_events_.pop();
        }

        try
        {
            publish(event.id, event.data.get());
        }
        catch (const std::exception &error)
        {
            RY_ERR(error.what());
        }
        catch (...)
        {
            RY_ERR("Unhandled exception in async event callback");
        }
    }
}

std::vector<module *> &module::all_modules()
{
    static std::vector<module *> modules;
    return modules;
}

module::module()
{
    all_modules().push_back(this);
}

module::~module()
{
    // The derived object must stop the worker before its state is destroyed.
    if (thread_.joinable())
        std::terminate();

    auto &modules = all_modules();
    const auto it = std::find(modules.begin(), modules.end(), this);
    if (it != modules.end())
        modules.erase(it);
}

std::string module::get_name() { return "?"; }

bool module::is_running() const noexcept { return running_.load(); }

void module::request_stop() noexcept { exit_requested_.store(true); }

bool module::stop_requested() const noexcept { return exit_requested_.load(); }

void module::thread_exec()
{
    while (!stop_requested())
        update();
}

void module::start()
{
    if (!register_update_thread_ || thread_.joinable())
        return;

    RY_LOG("module", get_name());
    exit_requested_.store(false);
    thread_ = std::thread([this]
                          {
                              running_.store(true);
                              thread_exec();
                              running_.store(false);
                          });
}

void module::stop()
{
    if (!thread_.joinable())
        return;

    request_stop();
    thread_.join();
    RY_LOG("module", get_name());
}

void module::start_all()
{
    for (auto *entry : all_modules())
        entry->start();
}

void module::stop_all()
{
    for (auto *entry : all_modules())
        entry->stop();
}

void module::restart_all()
{
    stop_all();
    start_all();
}
}

#endif // RY_IMPL
