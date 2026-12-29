#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <stack>
#include <vector>

#include <boost/asio.hpp>

#include "TCPConnection.hpp"

namespace stack_server
{
    /// \brief A class representing a TCP server accepting and handling connections.
    ///
    /// All handlers run on the single thread calling \ref start, so the state needs no locks.
    class TCPServer
    {
    public:
        /// \brief Constructor for TCPServer
        /// \param[in] port The port number (0 lets the system choose a free one)
        /// \param[in] max_message_stack_size The maximum amount of messages in the stack
        /// \param[in] max_num_connections The maximum number of opened connections (excluding long polled ones)
        /// \param[in] expired_connection_time The time after which a connection can be dropped in favour of a new one
        TCPServer(std::uint16_t port,
                  std::size_t max_message_stack_size,
                  std::size_t max_num_connections,
                  std::chrono::milliseconds expired_connection_time);

        /// \brief Runs the server on the calling thread, until \ref stop is called
        void start();

        /// \brief Stops the server. Can be called from any thread.
        void stop();

        /// \brief Gets the port the server is listening on
        std::uint16_t port() const;

    private:
        using connection_pointer = TCPConnection::connection_pointer;

        /// \brief A push request waiting for space in the stack
        struct WaitingPush
        {
            connection_pointer connection; ///< The connection to answer
            Message message;               ///< The message to store
        };

        /// \brief Accepts the next connection
        void accept();

        /// \brief Admits an accepted connection or, if the server is busy, rejects it
        void handle_connection(const connection_pointer& connection);

        /// \brief Handles a complete request
        void handle_request(const connection_pointer& connection, RequestType request_type, Message message);

        /// \brief Stores a message in the stack and confirms it to the client
        void push_message(const connection_pointer& connection, Message message);

        /// \brief Sends the top of the stack to the client. The message returns to the stack if it cannot be sent.
        void pop_message(const connection_pointer& connection);

        /// \brief Serves the long polled connections, oldest first, for as long as the stack allows it
        void serve_waiting_connections();

        /// \brief If the stack has no space, counting the messages that are being sent and could still return to it
        bool is_stack_full() const;

        boost::asio::io_context io_context_;       ///< The context executing the completion handlers
        boost::asio::ip::tcp::acceptor acceptor_;  ///< Accepts the new connections
        boost::asio::steady_timer accept_timer_;   ///< Delays the next accept after an error

        std::stack<Message> message_stack_;           ///< The stack of received messages
        std::size_t num_messages_being_sent_{0};      ///< The messages popped, but not completely sent yet
        std::vector<connection_pointer> connections_; ///< The current connections, oldest first (excluding long polled ones)
        std::deque<connection_pointer> waiting_pops_; ///< The long polled pop connections, oldest first
        std::deque<WaitingPush> waiting_pushes_;      ///< The long polled push connections, oldest first

        std::size_t max_message_stack_size_;                ///< The maximum size of \ref message_stack_
        std::size_t max_num_connections_;                   ///< The maximum size of \ref connections_
        std::chrono::milliseconds expired_connection_time_; ///< The time after which a connection can be dropped
    };

} // namespace stack_server
