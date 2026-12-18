#ifndef PETROLENGINE_SINGLETON_HPP
#define PETROLENGINE_SINGLETON_HPP

#include <typeinfo>

#include "SingletonStorage.hpp"

namespace core {
    template<typename T>
    class Singleton {
    public:
        static T *instance() {
            return static_cast<T *>(detail::singletonGet(typeid(T).name()));
        }

    protected:
        Singleton() {
            detail::singletonSet(typeid(T).name(), static_cast<T *>(this));
        }

        ~Singleton() {
            if (detail::singletonGet(typeid(T).name()) == static_cast<T *>(this))
                detail::singletonSet(typeid(T).name(), nullptr);
        }

        Singleton(const Singleton &) = delete;

        Singleton &operator=(const Singleton &) = delete;
    };
}

#endif
