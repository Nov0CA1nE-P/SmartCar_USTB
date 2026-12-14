#include "vehicle_comm.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio/connect.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/system/error_code.hpp>

#include "protocol.h"

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using WsStream = websocket::stream<tcp::socket>;
using ErrorCode = boost::system::error_code;

typedef struct {
    std::vector<uint8_t> data;
    int text;
} OutMessage;

struct CommContext {
    net::io_context ioc;
    tcp::resolver resolver;
    net::steady_timer retry;
    net::executor_work_guard<net::io_context::executor_type> work;
    std::shared_ptr<WsStream> ws;
    std::mutex connect_mutex;
    std::mutex write_mutex;
    bool connected = false;
    bool write_pending = false;
    const VehicleComm_CommandCallback callback;

    explicit CommContext(VehicleComm_CommandCallback command_callback)
        : resolver(ioc), retry(ioc), work(ioc.get_executor()), callback(command_callback) {}
};

static std::unique_ptr<CommContext> g_context;
static std::mutex g_lifecycle_mutex;
static std::mutex g_config_mutex;
static std::mutex g_queue_mutex;
static std::condition_variable g_queue_cv;
static std::queue<OutMessage> g_queue;
static std::atomic<int> g_running(0);
static std::atomic<int> g_initialized(0);
static std::atomic<bool> g_disconnect_logged(false);
static std::string g_host;
static uint16_t g_port = 0;
static std::thread g_send_thread;
static std::thread g_receive_thread;

static void push_out_message(OutMessage *message)
{
    constexpr size_t kMaxOutQueue = 16;
    {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        while (g_queue.size() >= kMaxOutQueue) {
            g_queue.pop();
        }
        g_queue.push(std::move(*message));
    }
    g_queue_cv.notify_one();
}

static void close_socket_locked(const std::shared_ptr<WsStream> &ws)
{
    if (ws) {
        ErrorCode error;
        ws->next_layer().shutdown(tcp::socket::shutdown_both, error);
        ws->next_layer().close(error);
    }
}

static bool invalidate_session(const std::shared_ptr<WsStream> &failed_ws)
{
    if (!g_context) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_context->connect_mutex);
    if (g_context->ws != failed_ws) {
        return false;
    }
    close_socket_locked(failed_ws);
    g_context->ws.reset();
    std::lock_guard<std::mutex> queue_lock(g_queue_mutex);
    g_context->connected = false;
    return true;
}

static std::shared_ptr<WsStream> ensure_connected(void);

static std::pair<std::string, uint16_t> configured_endpoint(void)
{
    std::lock_guard<std::mutex> lock(g_config_mutex);
    return {g_host, g_port};
}

static void session_failed(const std::shared_ptr<WsStream> &ws, const std::string &reason)
{
    if (!invalidate_session(ws) || g_running.load() == 0) {
        return;
    }
    if (!g_disconnect_logged.exchange(true)) {
        const auto endpoint = configured_endpoint();
        std::cerr << "[Comm] waiting for upper computer " << endpoint.first << ":" << endpoint.second
                  << " (" << reason << ")" << std::endl;
    }
    g_context->retry.expires_after(std::chrono::milliseconds(500));
    g_context->retry.async_wait([](const ErrorCode &error) {
        if (!error) {
            ensure_connected();
        }
    });
}

static std::shared_ptr<WsStream> current_session(void)
{
    std::lock_guard<std::mutex> lock(g_context->connect_mutex);
    return g_context->ws;
}

static void receive_loop(const std::shared_ptr<WsStream> &ws,
                         const std::shared_ptr<beast::flat_buffer> &buffer)
{
    ws->async_read(*buffer, [ws, buffer](const ErrorCode &error, size_t) {
        if (g_running.load() == 0 || current_session() != ws) {
            return;
        }
        if (error) {
            session_failed(ws, error.message());
            return;
        }
        try {
            if (g_context->callback != NULL) {
                std::string text = beast::buffers_to_string(buffer->data());
                g_context->callback(text.c_str());
            }
        } catch (const std::exception &exception) {
            session_failed(ws, exception.what());
            return;
        }
        buffer->consume(buffer->size());
        receive_loop(ws, buffer);
    });
}

static bool can_continue(const std::shared_ptr<WsStream> &ws, const ErrorCode &error)
{
    if (g_running.load() == 0) {
        return false;
    }
    if (error) {
        session_failed(ws, error.message());
        return false;
    }
    return true;
}

static void handshake_session(const std::shared_ptr<WsStream> &ws, const std::string &host_header)
{
    ws->async_handshake(host_header, "/", [ws, host_header](const ErrorCode &error) {
        if (!can_continue(ws, error)) {
            return;
        }
        g_disconnect_logged.store(false);
        std::cout << "[Comm] connected to " << host_header << std::endl;
        {
            std::lock_guard<std::mutex> lock(g_queue_mutex);
            g_context->connected = true;
        }
        g_queue_cv.notify_one();
        receive_loop(ws, std::make_shared<beast::flat_buffer>());
    });
}

static std::shared_ptr<WsStream> ensure_connected(void)
{
    std::lock_guard<std::mutex> lock(g_context->connect_mutex);
    if (g_running.load() == 0) {
        return {};
    }
    if (!g_context->ws) {
        auto ws = std::make_shared<WsStream>(g_context->ioc);
        g_context->ws = ws;
        const auto endpoint = configured_endpoint();
        const std::string port_text = std::to_string((int)endpoint.second);
        const std::string host_header = endpoint.first + ":" + port_text;
        g_context->resolver.async_resolve(endpoint.first, port_text,
            [ws, host_header](const ErrorCode &error, const tcp::resolver::results_type &results) {
                if (can_continue(ws, error)) {
                    net::async_connect(ws->next_layer(), results,
                        [ws, host_header](const ErrorCode &connect_error, const tcp::endpoint &) {
                            if (can_continue(ws, connect_error)) {
                                handshake_session(ws, host_header);
                            }
                        });
                }
            });
    }
    return g_context->ws;
}

static void finish_write(void)
{
    {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        g_context->write_pending = false;
    }
    g_queue_cv.notify_one();
}

static void write_message(const std::shared_ptr<OutMessage> &message)
{
    const auto ws = current_session();
    if (g_running.load() == 0 || !ws || !ws->is_open()) {
        finish_write();
        return;
    }
    std::lock_guard<std::mutex> lock(g_context->write_mutex);
    ws->text(message->text != 0);
    ws->async_write(net::buffer(message->data), [ws, message](const ErrorCode &error, size_t) {
        if (error) {
            session_failed(ws, error.message());
        }
        finish_write();
    });
}

static void send_loop(void)
{
    while (g_running.load() != 0) {
        OutMessage message;
        {
            std::unique_lock<std::mutex> lock(g_queue_mutex);
            g_queue_cv.wait(lock, [] {
                return g_running.load() == 0 ||
                       (g_context->connected && !g_context->write_pending && !g_queue.empty());
            });
            if (g_running.load() == 0) {
                break;
            }
            message = std::move(g_queue.front());
            g_queue.pop();
            g_context->write_pending = true;
        }
        net::post(g_context->ioc, [message = std::make_shared<OutMessage>(std::move(message))] {
            write_message(message);
        });
    }
}

static void stop_locked(void)
{
    {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        g_running.store(0);
    }
    g_queue_cv.notify_all();

    if (g_receive_thread.joinable()) {
        auto closed = std::make_shared<std::promise<void> >();
        auto done = closed->get_future();
        net::post(g_context->ioc, [closed] {
            g_context->resolver.cancel();
            ErrorCode error;
            g_context->retry.cancel(error);
            {
                std::lock_guard<std::mutex> lock(g_context->connect_mutex);
                auto ws = std::move(g_context->ws);
                close_socket_locked(ws);
            }
            closed->set_value();
        });
        done.wait();
    }
    if (g_send_thread.joinable()) {
        g_send_thread.join();
    }
    g_context->work.reset();
    if (g_receive_thread.joinable()) {
        g_receive_thread.join();
    }

    g_context.reset();
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    while (!g_queue.empty()) {
        g_queue.pop();
    }
}

/**
 * @brief 初始化车辆通信模块。
 * @param host 上位机 IP 地址。
 * @param port 上位机端口。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int VehicleComm_Init(const char *host, uint16_t port)
{
    if (host == NULL || port == 0) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(g_config_mutex);
    g_host = host;
    g_port = port;
    g_initialized.store(1);
    return 0;
}

/**
 * @brief 启动车辆通信收发线程。
 * @param callback 上位机文本指令回调。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int VehicleComm_Start(VehicleComm_CommandCallback callback)
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (g_initialized.load() == 0 || g_running.load() != 0) {
        return -1;
    }

    g_context.reset(new CommContext(callback));
    g_disconnect_logged.store(false);
    g_running.store(1);

    try {
        g_receive_thread = std::thread([] {
            ensure_connected();
            g_context->ioc.run();
        });
        g_send_thread = std::thread(send_loop);
    } catch (const std::system_error &exception) {
        std::cerr << "[Comm] worker startup failed: " << exception.what() << std::endl;
        stop_locked();
        return -1;
    }
    return 0;
}

/**
 * @brief 停止车辆通信并释放资源。
 * @retval 无。
 */
void VehicleComm_Stop(void)
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    if (g_context) {
        stop_locked();
    }
}

/**
 * @brief 发送一帧图像。
 * @param jpeg JPEG 数据。
 * @param jpeg_len JPEG 数据长度。
 * @param meta 图像 meta 文本。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int VehicleComm_SendImage(const uint8_t *jpeg, size_t jpeg_len, const char *meta)
{
    if (jpeg == NULL || meta == NULL || g_initialized.load() == 0) {
        return -1;
    }

    size_t total_size = 1 + 4 + strlen(meta) + jpeg_len;
    std::vector<uint8_t> frame(total_size);
    int written = Protocol_BuildImageFrame(jpeg, jpeg_len, meta,
                                           frame.data(), frame.size());
    if (written < 0) {
        return -1;
    }
    frame.resize((size_t)written);

    OutMessage message;
    message.data = std::move(frame);
    message.text = 0;
    push_out_message(&message);
    return 0;
}

/**
 * @brief 发送文本消息。
 * @param text 待发送文本。
 * @retval 0 成功。
 * @retval -1 失败。
 */
int VehicleComm_SendText(const char *text)
{
    if (text == NULL || g_initialized.load() == 0) {
        return -1;
    }

    OutMessage message;
    const uint8_t *begin = (const uint8_t *)text;
    const uint8_t *end = begin + strlen(text);
    message.data.assign(begin, end);
    message.text = 1;
    push_out_message(&message);
    return 0;
}
