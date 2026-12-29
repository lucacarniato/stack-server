#include <chrono>
#include <exception>
#include <iostream>

#include "TCPServer.hpp"

int main()
{
    try
    {
        stack_server::TCPServer server(8080, 100, 100, std::chrono::seconds(10));
        server.start();
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }

    return 0;
}
