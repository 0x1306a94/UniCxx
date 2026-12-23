#pragma once

#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

namespace unicxx {

struct BizError {
    int32_t code = 0;
    std::string message;

    bool operator==(const BizError &) const = default;
};

template <typename T, typename E = BizError>
class Result {
  public:
    static Result ok(T value) {
        return Result(std::in_place_index<0>, std::move(value));
    }
    static Result err(E error) {
        return Result(std::in_place_index<1>, std::move(error));
    }

    bool isOk() const {
        return storage_.index() == 0;
    }
    bool isErr() const {
        return storage_.index() == 1;
    }
    explicit operator bool() const {
        return isOk();
    }

    const T &value() const {
        const T *ptr = std::get_if<0>(&storage_);
        assert(ptr != nullptr);
        return *ptr;
    }

    T &value() {
        T *ptr = std::get_if<0>(&storage_);
        assert(ptr != nullptr);
        return *ptr;
    }

    T &&takeValue() {
        T *ptr = std::get_if<0>(&storage_);
        assert(ptr != nullptr);
        return std::move(*ptr);
    }

    const E &error() const {
        const E *ptr = std::get_if<1>(&storage_);
        assert(ptr != nullptr);
        return *ptr;
    }

  private:
    template <size_t I, typename... Args>
    explicit Result(std::in_place_index_t<I> index, Args &&...args)
        : storage_(index, std::forward<Args>(args)...) {
    }

    std::variant<T, E> storage_;
};

template <typename E>
class Result<void, E> {
  public:
    static Result ok() {
        return Result();
    }
    static Result err(E error) {
        return Result(std::move(error));
    }

    bool isOk() const {
        return storage_.index() == 0;
    }
    bool isErr() const {
        return storage_.index() == 1;
    }
    explicit operator bool() const {
        return isOk();
    }

    const E &error() const {
        const E *ptr = std::get_if<1>(&storage_);
        assert(ptr != nullptr);
        return *ptr;
    }

  private:
    Result()
        : storage_(std::in_place_index<0>, std::monostate{}) {
    }
    explicit Result(E error)
        : storage_(std::in_place_index<1>, std::move(error)) {
    }

    std::variant<std::monostate, E> storage_;
};

}  // namespace unicxx
