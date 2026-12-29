# Stack server

## Introduction

Stack server is a TCP server, written in C++20 with Boost.Asio, that keeps messages in a stack (last in, first out).
It listens on port 8080. A client opens a connection, sends one request and receives one response.

| Request | Bytes sent | Response |
|---|---|---|
| Push | header with the first bit 0 and the payload size (0 to 127) in the other seven, then the payload | `0x00` |
| Pop | header with the first bit 1 (`0x80`) | the message as it was pushed (header and payload), then `0x00` |

- A pop on an empty stack waits for a message. A push on a full stack (100 messages) waits for space. Waiting clients
  are served oldest first.
- At most 100 connections are open at the same time, not counting the waiting ones. When the limit is reached, a new
  client replaces the oldest connection if that is older than 10 seconds. Otherwise it receives `0xFF` (busy).
- A client that closes its side of the connection while waiting is considered disconnected.
- If a message cannot be sent, it returns to the stack.

All the handlers run on one thread, so the stack needs no locks.

## Build

The build requirements are:

- CMake 3.19.3 or higher
- A C++20 compatible compiler
- Boost 1.70 or higher, headers only (tested with 1.84 and 1.90)

Linux

```bash
cmake -S . -B xbuild -G"Unix Makefiles"
cmake --build xbuild
./xbuild/stack_server
```

## Test

```bash
ctest --test-dir xbuild --output-on-failure
```

To run the tests with sanitizers, configure with `-DSTACK_SERVER_SANITIZERS=address,undefined` or
`-DSTACK_SERVER_SANITIZERS=thread`.

If the thread sanitizer stops with `unexpected memory mapping`, run the tests with `setarch -R ctest --test-dir xbuild`.
