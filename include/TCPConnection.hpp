#pragma once

#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

#include <boost/asio.hpp>

#include "RequestType.hpp"

namespace stack_server
{
    /// \brief A message as it travels on the wire: one header byte followed by the payload
    using Message = std::vector<unsigned char>;

    /// \brief A class representing a TCP connection. It only does socket input and output, the server owns the message stack.
    class TCPConnection : public std::enable_shared_from_this<TCPConnection>
    {
    public:
        using connection_pointer = std::shared_ptr<TCPConnection>;
        using request_handler = std::function<void(const boost::system::error_code&, RequestType, Message)>;
        using write_handler = std::function<void(const boost::system::error_code&)>;

        /// \brief Factory method for creating a new TCPConnection
        /// \param[in] socket The accepted socket
        static connection_pointer create(boost::asio::ip::tcp::socket socket);

        /// \brief Reads one request asynchronously: the header and, for a push, the payload
        /// \param[in] handler Called with the request, or with the error that prevented reading it
        void async_read_request(request_handler handler);

        /// \brief Writes a response asynchronously
        /// \param[in] response The bytes to write
        /// \param[in] handler Called when all bytes are written, or with the error that prevented it
        void async_write_response(Message response, write_handler handler);

        /// \brief Watches a waiting connection for a disconnection of the client
        /// \param[in] handler Called once if the client disconnects before \ref finish or \ref close is called
        void watch_disconnection(std::function<void()> handler);

        /// \brief Closes the connection after a response, giving the client the time to read it
        void finish();

        /// \brief Closes the connection immediately, cancelling the pending operations
        void close();

        /// \brief Gets the time elapsed since the connection was accepted
        std::chrono::steady_clock::duration age() const;

    private:
        /// \brief Constructor
        /// \param[in] socket The accepted socket
        explicit TCPConnection(boost::asio::ip::tcp::socket socket);

        /// \brief Reads and discards incoming bytes until the client disconnects or the socket is closed
        void discard_input();

        static constexpr std::chrono::seconds linger_time{1}; ///< Maximum time given to the client to read the response

        boost::asio::ip::tcp::socket socket_;                  ///< Connection socket
        boost::asio::steady_timer linger_timer_;               ///< Bounds the duration of \ref finish
        std::chrono::steady_clock::time_point start_time_;     ///< The time the connection was accepted
        Message request_;                                      ///< The request being read
        Message response_;                                     ///< The response being written
        std::array<unsigned char, 128> discarded_{};           ///< The buffer for the discarded bytes
        std::function<void()> disconnection_handler_;          ///< Called when a waiting client disconnects
        bool is_discarding_{false};                            ///< If \ref discard_input is already running
    };
} // namespace stack_server
