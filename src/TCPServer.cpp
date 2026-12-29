#include "TCPServer.hpp"

#include <utility>

using namespace stack_server;

namespace
{
    constexpr unsigned char valid_response = 0x00;
    constexpr unsigned char busy_response = 0xFF;
    constexpr std::chrono::milliseconds accept_retry_delay{100};
} // namespace

TCPServer::TCPServer(std::uint16_t port,
                     std::size_t max_message_stack_size,
                     std::size_t max_num_connections,
                     std::chrono::milliseconds expired_connection_time)
    : acceptor_(io_context_, boost::asio::ip::tcp::endpoint(boost::asio::ip::tcp::v4(), port)),
      accept_timer_(io_context_),
      max_message_stack_size_(max_message_stack_size),
      max_num_connections_(max_num_connections),
      expired_connection_time_(expired_connection_time)
{
    accept();
}

void TCPServer::start()
{
    io_context_.run();
}

void TCPServer::stop()
{
    io_context_.stop();
}

std::uint16_t TCPServer::port() const
{
    return acceptor_.local_endpoint().port();
}

void TCPServer::accept()
{
    acceptor_.async_accept(
        [this](const boost::system::error_code& error_code, boost::asio::ip::tcp::socket socket)
        {
            if (error_code)
            {
                // For example, too many open files: keep the server alive and try again later
                accept_timer_.expires_after(accept_retry_delay);
                accept_timer_.async_wait([this](const boost::system::error_code&) { accept(); });
                return;
            }
            handle_connection(TCPConnection::create(std::move(socket)));
            accept();
        });
}

void TCPServer::handle_connection(const connection_pointer& connection)
{
    if (connections_.size() >= max_num_connections_)
    {
        if (connections_.empty() || connections_.front()->age() <= expired_connection_time_)
        {
            connection->async_write_response({busy_response}, [connection](const boost::system::error_code&) { connection->finish(); });
            return;
        }
        // Drop the oldest connection. Its pending operation fails and does the rest of the cleaning.
        connections_.front()->close();
        connections_.erase(connections_.begin());
    }

    connections_.emplace_back(connection);
    connection->async_read_request(
        [this, connection](const boost::system::error_code& error_code, RequestType request_type, Message message)
        {
            if (error_code)
            {
                std::erase(connections_, connection);
                connection->close();
                return;
            }
            handle_request(connection, request_type, std::move(message));
        });
}

void TCPServer::handle_request(const connection_pointer& connection, RequestType request_type, Message message)
{
    if (request_type == RequestType::Push && is_stack_full())
    {
        std::erase(connections_, connection);
        waiting_pushes_.push_back({connection, std::move(message)});
        connection->watch_disconnection(
            [this, waiting = connection.get()]
            { std::erase_if(waiting_pushes_, [waiting](const WaitingPush& push) { return push.connection.get() == waiting; }); });
        return;
    }
    if (request_type == RequestType::Pop && message_stack_.empty())
    {
        std::erase(connections_, connection);
        waiting_pops_.push_back(connection);
        connection->watch_disconnection(
            [this, waiting = connection.get()]
            { std::erase_if(waiting_pops_, [waiting](const connection_pointer& pop) { return pop.get() == waiting; }); });
        return;
    }

    if (request_type == RequestType::Push)
    {
        push_message(connection, std::move(message));
    }
    else
    {
        pop_message(connection);
    }
    serve_waiting_connections();
}

void TCPServer::push_message(const connection_pointer& connection, Message message)
{
    message_stack_.push(std::move(message));
    connection->async_write_response(
        {valid_response},
        [this, connection](const boost::system::error_code&)
        {
            std::erase(connections_, connection);
            connection->finish();
        });
}

void TCPServer::pop_message(const connection_pointer& connection)
{
    // Take the message now, so that no other pop can send the same one
    auto message = std::move(message_stack_.top());
    message_stack_.pop();
    ++num_messages_being_sent_;

    auto response = message;
    response.push_back(valid_response);
    connection->async_write_response(
        std::move(response),
        [this, connection, message = std::move(message)](const boost::system::error_code& error_code)
        {
            --num_messages_being_sent_;
            if (error_code)
            {
                message_stack_.push(message);
            }
            std::erase(connections_, connection);
            connection->finish();
            serve_waiting_connections();
        });
}

void TCPServer::serve_waiting_connections()
{
    while (true)
    {
        if (!waiting_pops_.empty() && !message_stack_.empty())
        {
            const auto connection = waiting_pops_.front();
            waiting_pops_.pop_front();
            pop_message(connection);
        }
        else if (!waiting_pushes_.empty() && !is_stack_full())
        {
            auto push = std::move(waiting_pushes_.front());
            waiting_pushes_.pop_front();
            push_message(push.connection, std::move(push.message));
        }
        else
        {
            return;
        }
    }
}

bool TCPServer::is_stack_full() const
{
    return message_stack_.size() + num_messages_being_sent_ >= max_message_stack_size_;
}
