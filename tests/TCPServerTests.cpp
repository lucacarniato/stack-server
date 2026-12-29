#define BOOST_TEST_MODULE StackServerTests
#include <boost/test/included/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <sys/socket.h>
#include <sys/time.h>

#include "TCPServer.hpp"

using namespace std::chrono_literals;
using boost::asio::ip::tcp;

namespace
{
    const std::string pop_request = "\x80";
    const std::string valid = std::string(1, '\0');
    const std::string busy = "\xFF";

    std::string encode(const std::string& payload)
    {
        return std::string(1, static_cast<char>(payload.size())) + payload;
    }

    /// A server running on its own thread
    struct RunningServer
    {
        explicit RunningServer(std::size_t max_messages = 100, std::size_t max_connections = 100, std::chrono::milliseconds expired = 10s)
            : server(0, max_messages, max_connections, expired), port(server.port()), thread([this] { server.start(); })
        {
        }
        ~RunningServer()
        {
            server.stop();
            thread.join();
        }

        stack_server::TCPServer server;
        std::uint16_t port;
        std::thread thread;
    };

    /// A blocking client, whose reads fail after a timeout
    struct Client
    {
        explicit Client(const RunningServer& server, const std::string& request = "") : socket(context)
        {
            socket.connect({boost::asio::ip::address_v4::loopback(), server.port});
            const timeval timeout{3, 0};
            ::setsockopt(socket.native_handle(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            send(request);
        }
        void send(const std::string& bytes)
        {
            boost::asio::write(socket, boost::asio::buffer(bytes));
        }
        /// Everything the server sends until it closes the connection
        std::string receive()
        {
            std::string result;
            char buffer[256];
            while (true)
            {
                const auto size = ::recv(socket.native_handle(), buffer, sizeof(buffer), 0);
                if (size < 0)
                {
                    return result + "<error or timeout>";
                }
                if (size == 0)
                {
                    return result;
                }
                result.append(buffer, static_cast<std::size_t>(size));
            }
        }
        boost::asio::io_context context;
        tcp::socket socket;
    };

    std::string push(const RunningServer& server, const std::string& payload)
    {
        return Client(server, encode(payload)).receive();
    }
    std::string pop(const RunningServer& server)
    {
        return Client(server, pop_request).receive();
    }
    /// Time for the server to process what was sent
    void settle()
    {
        std::this_thread::sleep_for(100ms);
    }
} // namespace

BOOST_AUTO_TEST_CASE(MessagesArePoppedInReverseOrder)
{
    RunningServer server;
    BOOST_TEST(push(server, "first") == valid);
    BOOST_TEST(push(server, "second") == valid);
    BOOST_TEST(pop(server) == encode("second") + valid);
    BOOST_TEST(pop(server) == encode("first") + valid);
}

BOOST_AUTO_TEST_CASE(EmptyAndLargestPayloads)
{
    RunningServer server;
    const std::string largest(127, 'x');
    BOOST_TEST(push(server, "") == valid);
    BOOST_TEST(push(server, largest) == valid);
    BOOST_TEST(pop(server) == encode(largest) + valid);
    BOOST_TEST(pop(server) == encode("") + valid);
}

BOOST_AUTO_TEST_CASE(PayloadSentInPieces)
{
    RunningServer server;
    Client client(server, "\x04");
    settle();
    client.send("ab");
    settle();
    client.send("cd");
    BOOST_TEST(client.receive() == valid);
    BOOST_TEST(pop(server) == encode("abcd") + valid);
}

BOOST_AUTO_TEST_CASE(SilentClientDoesNotBlockTheOthers)
{
    RunningServer server;
    Client silent(server);
    settle();
    BOOST_TEST(push(server, "a") == valid);
}

BOOST_AUTO_TEST_CASE(PopWaitsForAMessage)
{
    RunningServer server;
    Client first(server, pop_request);
    settle();
    Client second(server, pop_request);
    settle();
    BOOST_TEST(push(server, "a") == valid);
    BOOST_TEST(push(server, "b") == valid);
    BOOST_TEST(first.receive() == encode("a") + valid);
    BOOST_TEST(second.receive() == encode("b") + valid);
}

BOOST_AUTO_TEST_CASE(PushWaitsForSpace)
{
    RunningServer server(1);
    BOOST_TEST(push(server, "a") == valid);
    Client waiting(server, encode("b"));
    settle();
    BOOST_TEST(pop(server) == encode("a") + valid);
    BOOST_TEST(waiting.receive() == valid);
    BOOST_TEST(pop(server) == encode("b") + valid);
}

BOOST_AUTO_TEST_CASE(DisconnectedWaitingClientsAreForgotten)
{
    RunningServer server(1);
    {
        Client gone(server, pop_request);
        settle();
    }
    settle();
    BOOST_TEST(push(server, "a") == valid);
    {
        Client gone(server, encode("never stored"));
        settle();
    }
    settle();
    BOOST_TEST(pop(server) == encode("a") + valid);
    BOOST_TEST(push(server, "b") == valid);
    BOOST_TEST(pop(server) == encode("b") + valid);
}

BOOST_AUTO_TEST_CASE(IncompletePushIsNotStored)
{
    RunningServer server;
    {
        Client gone(server, "\x05" "ab");
    }
    settle();
    BOOST_TEST(push(server, "a") == valid);
    BOOST_TEST(pop(server) == encode("a") + valid);
    Client waiting(server, pop_request);
    settle();
    BOOST_TEST(waiting.socket.available() == 0U);
}

BOOST_AUTO_TEST_CASE(BusyServerRejectsNewConnections)
{
    RunningServer server(100, 1);
    Client silent(server);
    settle();
    // The request is sent too: the busy byte must arrive even if the server never reads it
    BOOST_TEST(push(server, "a") == busy);
}

BOOST_AUTO_TEST_CASE(ExpiredConnectionIsReplaced)
{
    RunningServer server(100, 1, 50ms);
    Client silent(server);
    settle();
    BOOST_TEST(push(server, "a") == valid);
    BOOST_TEST(silent.receive() == "");
}

BOOST_AUTO_TEST_CASE(WaitingClientsDoNotCountAsConnections)
{
    RunningServer server(100, 1);
    Client waiting(server, pop_request);
    settle();
    BOOST_TEST(push(server, "a") == valid);
    BOOST_TEST(waiting.receive() == encode("a") + valid);
}

BOOST_AUTO_TEST_CASE(ConcurrentClientsLoseAndDuplicateNothing)
{
    // More messages than space, so that pushes and pops both have to wait
    constexpr int num_threads = 8;
    constexpr int num_messages = 100;
    RunningServer server(5);

    std::vector<std::string> expected;
    std::vector<std::vector<std::string>> popped(num_threads);
    std::vector<int> num_failed_pushes(num_threads, 0);
    std::vector<std::thread> threads;
    for (int t = 0; t < num_threads; ++t)
    {
        for (int i = 0; i < num_messages; ++i)
        {
            expected.push_back(encode(std::to_string(t) + "-" + std::to_string(i)) + valid);
        }
        threads.emplace_back([&, t] {
            for (int i = 0; i < num_messages; ++i)
            {
                num_failed_pushes[t] += push(server, std::to_string(t) + "-" + std::to_string(i)) != valid;
            }
        });
        threads.emplace_back([&, t] {
            for (int i = 0; i < num_messages; ++i)
            {
                popped[t].push_back(pop(server));
            }
        });
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    std::vector<std::string> received;
    for (const auto& messages : popped)
    {
        received.insert(received.end(), messages.begin(), messages.end());
    }
    std::ranges::sort(expected);
    std::ranges::sort(received);
    BOOST_TEST((received == expected));
    BOOST_TEST(std::ranges::count(num_failed_pushes, 0) == num_threads);
}
