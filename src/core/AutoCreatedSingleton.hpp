#ifndef PETROLENGINE_AUTOCREATEDSINGLETON_HPP
#define PETROLENGINE_AUTOCREATEDSINGLETON_HPP

#include <typeinfo>

#include "SingletonStorage.hpp"

namespace core {
    template<typename T>
    class AutoCreatedSingleton {
    public:
        static T *instance() {
            T *existing = static_cast<T *>(detail::singletonGet(typeid(T).name()));
            if (!existing) {
                existing = new T();
                detail::singletonSet(typeid(T).name(), existing);
            }
            return existing;
        }

    protected:
        AutoCreatedSingleton() {
            detail::singletonSet(typeid(T).name(), static_cast<T *>(this));
        }

        ~AutoCreatedSingleton() {
            if (detail::singletonGet(typeid(T).name()) == static_cast<T *>(this))
                detail::singletonSet(typeid(T).name(), nullptr);
        }

        AutoCreatedSingleton(const AutoCreatedSingleton &) = delete;

        AutoCreatedSingleton &operator=(const AutoCreatedSingleton &) = delete;
    };
}

#endif
