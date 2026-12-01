# Week 10, Day 2 — TCP Gateway Skeleton

## Dependencies

- Linux environment.
- G++ with C++17 support.
- GNU Make.
- POSIX sockets and C++ thread support.
- Python 3.9 or newer for public tests.

No external libraries or Python packages are required for the gateway and public tests.

## Build Instructions

From the repository root:

```bash
cd day2
make
```

Executable location: `day2/gateway`.

## Execution

From the day2 directory:

```bash
./gateway 0.0.0.0:8500 127.0.0.1:8600
```

The first argument specifies the IPv4 listening address and port. The second argument specifies the authorizer IPv4 address and port.

## Architecture and Concurrency

The main thread owns the listening socket and accepts incoming client connections. Each client is assigned to a dedicated worker thread with its own connection to the authorizer.

Each worker uses `poll()` to monitor both sockets, `recv()` to receive bytes, and `send_all()` to handle partial writes. Bytes are forwarded without parsing or modifying ISO 8583 messages.

Both connected sockets are closed when the session ends. Session errors are handled independently to avoid affecting other clients.

## Public Test Results

From the day2 directory:

```bash
make test
```

| Test | Result |
|---|---|
| P1 — Authorization | PASS |
| P2 — Connection reuse | PASS |
| P3 — Two concurrent clients | PASS |
| P4 — Reconnect | PASS |
| P5 — Binary byte preservation | PASS |

Result: 5 out of 5 tests passed.

## Worksheet Questions

**1. Why can one recv() return only part of an ISO 8583 message?**

TCP is a byte-stream protocol that does not preserve application message boundaries. A single recv() may return only part of a message.

**2. What is the difference between the listening socket and an accepted socket?**

The listening socket waits for incoming connections. An accepted socket represents an established client connection and is used to send and receive data.

**3. Why does a successful send() not always mean that all requested bytes were sent?**

The operating system may accept fewer bytes than requested. The return value must be checked, and any remaining bytes must be sent through subsequent calls.

**4. How can the gateway serve several long-lived client connections concurrently?**

The main thread accepts new connections and assigns each client to a dedicated worker thread. Each worker independently manages its client and authorizer sockets.

**5. When one authorizer connection fails, what should happen to the other active clients?**

Only the affected session should be closed. Other active clients should continue operating independently.