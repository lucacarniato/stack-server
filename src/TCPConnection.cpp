#include "TCPConnection.hpp"

#include <utility>

using namespace stack_server;

TCPConnection::connection_pointer TCPConnection::create(boost::asio::ip::tcp::socket socket)
{
    return connection_pointer(new TCPConnection(std::move(socket)));
}

TCPConnection::TCPConnection(boost::asio::ip::tcp::socket socket)
    : socket_(std::move(socket)),
      linger_timer_(socket_.get_executor()),
      start_time_(std::chrono::steady_clock::now())
{
}

void TCPConnection::async_read_request(request_handler handler)
{
    request_.resize(1);
    boost::asio::async_read(
        socket_, boost::asio::buffer(request_),
        [self = shared_from_this(), handler = std::move(handler)](const boost::system::error_code& header_error, std::size_t) mutable
        {
            if (header_error)
            {
                handler(header_error, RequestType::None, {});
                return;
            }

            // The most significant bit selects the request type, the other seven are the payload size of a push
            const auto header = self->request_.front();
            if ((header & 0x80) != 0)
            {
                handler({}, RequestType::Pop, {});
                return;
            }

            const std::size_t payload_size = header & 0x7F;
            self->request_.resize(1 + payload_size);
            boost::asio::async_read(
                self->socket_, boost::asio::buffer(self->request_.data() + 1, payload_size),
                [self, handler = std::move(handler)](const boost::system::error_code& payload_error, std::size_t)
                {
                    handler(payload_error, RequestType::Push, std::move(self->request_));
                });
        });
}

void TCPConnection::async_write_response(Message response, write_handler handler)
{
    response_ = std::move(response);
    boost::asio::async_write(
        socket_, boost::asio::buffer(response_),
        [self = shared_from_this(), handler = std::move(handler)](const boost::system::error_code& error_code, std::size_t)
        {
            handler(error_code);
        });
}

void TCPConnection::watch_disconnection(std::function<void()> handler)
{
    disconnection_handler_ = std::move(handler);
    discard_input();
}

void TCPConnection::finish()
{
    disconnection_handler_ = nullptr;

    // Closing a socket with unread input resets the connection, and the client could lose the response.
    // Send the end of the stream first, then discard the input until the client closes or the time is over.
    boost::system::error_code ignored;
    socket_.shutdown(boost::asio::ip::tcp::socket::shutdown_send, ignored);

    linger_timer_.expires_after(linger_time);
    linger_timer_.async_wait(
        [self = shared_from_this()](const boost::system::error_code& error_code)
        {
            if (!error_code)
            {
                self->close();
            }
        });
    discard_input();
}

void TCPConnection::close()
{
    disconnection_handler_ = nullptr;
    linger_timer_.cancel();
    boost::system::error_code ignored;
    socket_.close(ignored);
}

std::chrono::steady_clock::duration TCPConnection::age() const
{
    return std::chrono::steady_clock::now() - start_time_;
}

void TCPConnection::discard_input()
{
    if (is_discarding_)
    {
        return;
    }
    is_discarding_ = true;
    socket_.async_read_some(
        boost::asio::buffer(discarded_),
        [self = shared_from_this()](const boost::system::error_code& error_code, std::size_t)
        {
            self->is_discarding_ = false;
            if (!error_code)
            {
                self->discard_input();
                return;
            }
            const auto handler = std::exchange(self->disconnection_handler_, nullptr);
            self->close();
            if (handler)
            {
                handler();
            }
        });
}
