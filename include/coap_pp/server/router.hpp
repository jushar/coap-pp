/**
 * Copyright (c) 2026 jushar
 * SPDX-License-Identifier: MIT
 */
#ifndef COAP_PP_SERVER_ROUTER_HPP
#define COAP_PP_SERVER_ROUTER_HPP

#include <cstddef>
#include <type_traits>
#include <utility>

#include "coap_pp/log.hpp"
#include "coap_pp/serde/deserialize.hpp"
#include "coap_pp/serde/serialize.hpp"
#include "coap_pp/server/resource.hpp"
#include "coap_pp/server/router_base.hpp"
#include "coap_pp/util/type_traits.hpp"

namespace coap_pp {

namespace detail {

// Extracts T from Request<T>.  Left undefined for non-Request types so that
// misuse results in a clear substitution failure.
template <typename>
struct RequestPayload;

template <typename T>
struct RequestPayload<Request<T>> {
  using type = T;
};

// Detects any specialisation of AsyncResponse<S>.
template <typename T>
struct is_async_response : std::false_type {};

template <typename S>
struct is_async_response<AsyncResponse<S>> : std::true_type {};

}  // namespace detail

// Groups a set of routes under a common base path and a shared
// Serializer/Deserializer pair.  All storage is caller-provided; no heap.
//
// The payload type for each route is deduced from the handler's first
// parameter:
//   const RawRequest&        – no serde, raw bytes in/out
//   const Request<T>&        – payload deserialized to T before the handler;
//                              deserialization failure → 4.00 Bad Request
//
// Synchronous handlers take only the request and return a Response<U>, which
// drives serialization:
//   Response<span<const std::byte>>  – raw bytes, no serialization
//   Response<U>                      – U is serialized via Serializer
//
// Async handlers additionally take a Router::AsyncResponse by
// value, return void and reply later via its Send().
//
// Usage:
//   using MyRouter = Router<NanopbSerializer, NanopbDeserializer>;
//
//   // Member function:
//   MyRouter::Bind<&Ctrl::HandleRaw>(ctrl)    // takes const RawRequest&
//   MyRouter::Bind<&Ctrl::HandleData>(ctrl)   // takes const Request<Data>&
//   MyRouter::Bind<&Ctrl::HandleSlow>(ctrl)   // takes const Request<Data>&,
//                                             //   MyRouter::AsyncResponse
//
//   // Lambda / free function:
//   MyRouter::Bind([](const RawRequest& req) { ... })
//   MyRouter::Bind([](const Request<Data>& req) -> Response<Result> { ... })
//   MyRouter::Bind([](const Request<Data>& req,
//                     MyRouter::AsyncResponse res) { ... })
template <typename Serializer = NoopSerializer,
          typename Deserializer = NoopDeserializer>
class Router : public RouterBase {
 public:
  using RouterBase::RouterBase;

  // Second parameter of this router's async handlers.
  using AsyncResponse = coap_pp::AsyncResponse<Serializer>;

  // Bind a const member function pointer. Return type is deduced from the
  // member function signature.
  template <auto MemFn, typename Obj>
  static RequestHandler Bind(Obj* self) {
    using MemFnT = decltype(MemFn);
    constexpr std::size_t kArity = detail::arity_v<MemFnT>;
    static_assert(kArity == 1 || kArity == 2,
                  "a handler takes (request) or (request, "
                  "AsyncResponse<Serializer>)");
    if constexpr (kArity == 2) {
      using A0 = detail::arg_t<MemFnT, 0>;
      using A1 = detail::arg_t<MemFnT, 1>;
      return BindImpl([self](A0 req, A1 res) {
        return (self->*MemFn)(std::forward<A0>(req), std::forward<A1>(res));
      });
    } else {
      using A0 = detail::first_arg_t<MemFnT>;
      return BindImpl([self](A0 req) {
        return (self->*MemFn)(std::forward<A0>(req));
      });
    }
  }

  // Bind any callable (lambda, free function pointer, functor).
  template <typename Fn>
  static RequestHandler Bind(Fn&& fn) {
    return BindImpl(std::forward<Fn>(fn));
  }

 private:
  template <typename Fn>
  static RequestHandler BindImpl(Fn&& fn) {
    using RawFn = std::decay_t<Fn>;
    constexpr std::size_t kArity = detail::arity_v<RawFn>;
    static_assert(kArity == 1 || kArity == 2,
                  "a handler takes (request) or (request, "
                  "AsyncResponse<Serializer>)");
    using Arg = std::decay_t<detail::first_arg_t<RawFn>>;

    if constexpr (std::is_same_v<Arg, RawRequest>) {
      // ── Raw handler: takes const RawRequest& ──────────────────────────────
      return [fn = std::forward<Fn>(fn)](
                 const RawRequest& req, WireSender& sender) -> HandlerResult {
        return Invoke(fn, req, sender);
      };
    } else {
      // ── Typed handler: takes const Request<T>& ───────────────────────────
      using T = typename detail::RequestPayload<Arg>::type;
      return [fn = std::forward<Fn>(fn)](
                 const RawRequest& req, WireSender& sender) -> HandlerResult {
        auto body = Deserialize<T, Deserializer>(req.payload);
        if (!body) {
          detail::Log<LogLevel::kWarning>("deserialization failed");
          sender(WireResponse{codes::kBadRequest});
          return HandlerResult::kSync;
        }
        return Invoke(fn, Request<T>{req, std::move(*body)}, sender);
      };
    }
  }

  // Runs fn for req: a sync handler's response is passed to sender, an async
  // handler receives an AsyncResponse for req instead.
  template <typename RawFn, typename Req>
  static HandlerResult Invoke(const RawFn& fn, Req&& req, WireSender& sender) {
    if constexpr (detail::arity_v<RawFn> == 2) {
      using Handle = std::decay_t<detail::arg_t<RawFn, 1>>;
      static_assert(detail::is_async_response<Handle>::value,
                    "the second parameter of an async handler must be "
                    "AsyncResponse<Serializer>");
      static_assert(std::is_same_v<Handle, AsyncResponse>,
                    "an async handler's AsyncResponse must use the router's "
                    "Serializer (Router<Serializer, ...>::AsyncResponse)");
      static_assert(std::is_invocable_v<const RawFn&, Req&&, AsyncResponse>,
                    "an async handler must take its AsyncResponse by value");
      static_assert(std::is_void_v<detail::return_t<RawFn>>,
                    "an async handler must return void; deliver the response "
                    "via AsyncResponse::Send()");
      if constexpr (std::is_invocable_v<const RawFn&, Req&&, AsyncResponse>) {
        fn(std::forward<Req>(req), AsyncResponse{req.Context()});
      }
      return HandlerResult::kAsync;
    } else {
      using Result = std::decay_t<std::invoke_result_t<const RawFn&, Req&&>>;
      static_assert(!std::is_void_v<Result>,
                    "a synchronous handler must return a Response; to reply "
                    "later, take an AsyncResponse<Serializer> as second "
                    "parameter");
      static_assert(!detail::is_async_response<Result>::value,
                    "returning an AsyncResponse is not supported: take an "
                    "AsyncResponse<Serializer> as second parameter and return "
                    "void instead");
      if constexpr (!std::is_void_v<Result> &&
                    !detail::is_async_response<Result>::value) {
        auto response = fn(std::forward<Req>(req));
        sender(detail::MakeWireResponse<Serializer>(response));
      }
      return HandlerResult::kSync;
    }
  }
};

}  // namespace coap_pp

#endif  // COAP_PP_SERVER_ROUTER_HPP
