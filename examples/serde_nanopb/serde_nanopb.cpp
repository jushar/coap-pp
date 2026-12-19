/**
 * Copyright (c) 2026 jushar
 * SPDX-License-Identifier: MIT
 */
#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <thread>

#include "coap_pp/content_formats.hpp"
#include "coap_pp/log.hpp"
#include "coap_pp/messaging/messenger.hpp"
#include "coap_pp/server/coap_server.hpp"
#include "coap_pp/server/observable.hpp"
#include "coap_pp_serde_nanopb/router.hpp"
#include "coap_pp_transport_posix/udp_transport.hpp"
#include "serde_nanopb.pb.h"

using namespace std::chrono_literals;
using namespace coap_pp;

static std::atomic<bool> g_running{true};

static constexpr std::string_view kHelloText = "Hello, CoAP World!";
static constexpr std::string_view kSlowText = "slow response";

class ExampleController final {
 private:
  auto HandleHello(const RawRequest&) const {
    return Response{codes::kContent,
                    as_bytes(span{kHelloText.data(), kHelloText.size()}),
                    ContentFormat::kTextPlain};
  }

  // Async: replies 2 seconds later from a separate thread. CON requests get
  // an empty ACK immediately; the reply follows as a separate CON.
  void HandleSlow(const RawRequest&, NanopbRouter::AsyncResponse res) const {
    std::thread([res = std::move(res)]() mutable {
      std::this_thread::sleep_for(2s);
      res.Send(Response{codes::kContent,
                        as_bytes(span{kSlowText.data(), kSlowText.size()}),
                        ContentFormat::kTextPlain});
    }).detach();
  }

  auto HandleWithPayload(const Request<demo_HelloRequest>& request) const {
    std::cout << "Got payload: { name = " << request.Body().name << " }"
              << std::endl;

    demo_HelloResponse response{.greeting = "Hello from protobuf!"};

    return Response{codes::kContent, response};
  }

  // Async variant of HandleWithPayload: replies with a protobuf greeting 2
  // seconds later. The request is only valid until the handler returns.
  void HandleSlowWithPayload(const Request<demo_HelloRequest>& request,
                             NanopbRouter::AsyncResponse res) const {
    std::cout << "Got payload (async): { name = " << request.Body().name
              << " }" << std::endl;

    std::thread([body = request.Body(), res = std::move(res)]() mutable {
      std::this_thread::sleep_for(2s);
      demo_HelloResponse response{};
      std::snprintf(response.greeting, sizeof(response.greeting),
                    "Hello %s, sorry for the wait!", body.name);
      res.Send(Response{codes::kContent, response});
    }).detach();
  }

 public:
  RouterBase& BuildRouter() {
    static std::array<Route, 5> routes{{
        {codes::kGet, "/hello",
         NanopbRouter::Bind<&ExampleController::HandleHello>(this)},
        {codes::kGet, "/slow",
         NanopbRouter::Bind<&ExampleController::HandleSlow>(this)},
        {codes::kPost, "/hello-world-pb",
         NanopbRouter::Bind<&ExampleController::HandleWithPayload>(this)},
        {codes::kPost, "/hello-world-pb-slow",
         NanopbRouter::Bind<&ExampleController::HandleSlowWithPayload>(this)},
        {codes::kPost, "/hello-lambda-pb",
         NanopbRouter::Bind([](const Request<demo_HelloRequest>& request) {
           std::cout << "Got payload (lambda): { name = " << request.Body().name
                     << " }" << std::endl;
           return Response{codes::kContent,
                           demo_HelloResponse{.greeting = "hello from lambda"}};
         })},
    }};
    static NanopbRouter router{"", routes};
    return router;
  }
};

int main() {
  // Setup logging
  SetLogHandler([](LogLevel level, std::string_view message) {
    std::cout << message << std::endl;
  });

  // Create transport
  PosixUdpTransport transport{5683};

  // Messenger (handles transmission of messages)
  MemoryPool<Messenger::PendingSlot, 4> con_pool{};
  Messenger messenger{transport, con_pool};

  // Server
  CoapServer server{messenger};

  // REST controllers
  ExampleController example_controller{};
  server.AddRouter(example_controller.BuildRouter());

  // RFC 7641: /counter-pb can be observed (GET with Observe=0); observers
  // receive a protobuf CounterValue notification whenever the value changes.
  Observable<4, NanopbSerializer> counter_observable{server};
  uint32_t counter = 0;
  const std::array<Route, 1> counter_routes{{
      {codes::kGet, "/counter-pb",
       NanopbRouter::Bind([&](const RawRequest& req) {
         Response resp{codes::kContent, demo_CounterValue{.value = counter}};
         counter_observable.HandleGet(req, resp.options);
         return resp;
       })},
  }};
  NanopbRouter counter_router{"", counter_routes};
  server.AddRouter(counter_router);

  if (transport.Start() != TransportError::kOk) {
    std::cerr << "Failed to start transport\n";
    return 1;
  }

  std::cout << "CoAP server listening on coap://127.0.0.1:5683\n";
  std::cout << "  GET  /hello  ->  2.05 Content: \"" << kHelloText << "\"\n";
  std::cout << "  GET  /slow   ->  2.05 Content (after 2s async delay)\n";
  std::cout
      << "  POST /hello-world-pb -> 2.05 Content: With protobuf payload\n";
  std::cout << "  POST /hello-world-pb-slow -> 2.05 Content: With protobuf "
               "payload (after 2s async delay)\n";
  std::cout << "  POST /hello  ->  4.05 Method Not Allowed\n";
  std::cout << "  GET  /other  ->  4.04 Not Found\n";
  std::cout << "  GET  /counter-pb (observable, increments every 5 s)\n";
  std::cout << "Press Ctrl+C to stop.\n";

  // Run main loop
  std::signal(SIGINT, [](int) { g_running = false; });

  uint32_t since_last_increment_ms = 0;
  while (g_running) {
    std::this_thread::sleep_for(100ms);
    messenger.Tick(100);

    since_last_increment_ms += 100;
    if (since_last_increment_ms >= 5000) {
      since_last_increment_ms = 0;
      ++counter;
      counter_observable.Notify(
          Response{codes::kContent, demo_CounterValue{.value = counter}});
    }
  }

  std::cout << "\nShutting down.\n";
  transport.Stop();
  return 0;
}
