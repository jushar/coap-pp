/**
 * Copyright (c) 2026 jushar
 * SPDX-License-Identifier: MIT
 */
#ifndef COAP_PP_UTIL_TYPE_TRAITS_HPP
#define COAP_PP_UTIL_TYPE_TRAITS_HPP

#include <cstddef>
#include <tuple>
#include <type_traits>

namespace coap_pp::detail {

// Return type, parameter count and declared parameter types of a lambda,
// functor, function pointer or member function pointer.
template <typename R, typename... Args>
struct Signature {
  using Return = R;
  static constexpr std::size_t kArity = sizeof...(Args);

  template <std::size_t I>
  using Arg = std::tuple_element_t<I, std::tuple<Args...>>;
};

template <typename F>
struct FunctionTraits : FunctionTraits<decltype(&std::decay_t<F>::operator())> {
};

template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...) const> : Signature<R, Args...> {};
template <typename R, typename C, typename... Args>
struct FunctionTraits<R (C::*)(Args...)> : Signature<R, Args...> {};
template <typename R, typename... Args>
struct FunctionTraits<R (*)(Args...)> : Signature<R, Args...> {};

// Declared return type of a callable.
template <typename F>
using return_t = typename FunctionTraits<F>::Return;

// Number of parameters of a callable.
template <typename F>
inline constexpr std::size_t arity_v = FunctionTraits<F>::kArity;

// I-th parameter type of a callable.
template <typename F, std::size_t I>
using arg_t = typename FunctionTraits<F>::template Arg<I>;

// First parameter type of a callable.
template <typename F>
using first_arg_t = arg_t<F, 0>;

}  // namespace coap_pp::detail

#endif  // COAP_PP_UTIL_TYPE_TRAITS_HPP
