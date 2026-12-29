// This file contains the code for the Type and Struct classes as well as other
// metaprogramming utilities
#pragma once
#include <type_traits>
#include <functional>

namespace UDBus
{
    // Casual forward declarations
    struct Variant;
    class Iterator;

    template<typename T>
    struct ContainerVariantTemplate;

    template<typename T, typename... T2>
    class Type;

    template<typename T, typename... T2>
    class Struct;

    template<typename T>
    concept IsTypeOrStruct = is_specialisation_of<Type, std::remove_cvref_t<T>>::value ||
                             is_specialisation_of<Struct, std::remove_cvref_t<T>>::value;

    struct IgnoreType
    {
        char data = 0;
    };

    // Use this if you don't want or need the information in a certain field of the message
    IgnoreType& ignore() noexcept;

    struct BumpType
    {
        char data = 0;
    };

    // Hack to support single-field messages
    BumpType& bump() noexcept;

// Simplifies the code a bit
#define UDBUS_FREE_TYPE(x) decltype(x)::destroy(x)

    // The bookkeeping that frees a schema tree. It lives here rather than inside Type because UDBUS_FREE_TYPE
    // resolves destroy through decltype(x), so whichever specialisation does not declare it simply fails to
    // compile — which is what used to happen to the single-field Type<T>. Both specialisations inherit it, and so
    // does every Struct through them.
    struct TypeDestroy
    {
        template<typename TT, typename... TT2>
        static void destroy(Type<TT, TT2...>& t) noexcept
        {
            bool bWasInArrayOrMap = false;
            bool bDestroyEverything = false;
            destroy_i(t, bWasInArrayOrMap, bDestroyEverything);
        }

        template<typename TT>
        static void destroyComplex(TT& t) noexcept
        {
            bool bWasInArrayOrMap = false;
            bool bDestroyEverything = false;
            routeDestroy(t, bWasInArrayOrMap, bDestroyEverything);
        }

    protected:
        // Only two things ever reach routeDestroy, and only one of them may be deleted.
        //
        // A *field* is what allocateArrayElements handed out with new, one per slot of a schema node it built for
        // an element. Those are ours to free. An *element* is a value sitting in the buffer of the array or map
        // being walked; the container allocated it and the container's own clear() disposes of it, so deleting it
        // here frees an interior pointer. bIsContainerElement is the only thing that tells the two apart:
        // bWasInArrayOrMap cannot, because it is equally true for a field of a struct that happens to live inside a
        // container, which very much does need freeing.
        template<typename TT>
        static void routeDestroy(TT& t, bool& bWasInArrayOrMap, bool& bDestroyEverything,
                                 const bool bIsContainerElement = false) noexcept
        {
            const bool bParentIsArrayOrMap = bWasInArrayOrMap;
            const bool bParentShouldDestroyEverything = bDestroyEverything;
            if constexpr (is_specialisation_of<Struct, TT>{})
            {
                if (t.bShouldBeFreed || t.bIsOrigin)
                    bDestroyEverything = true;

                destroy_i(t, bWasInArrayOrMap, bDestroyEverything);
                if (!bIsContainerElement && (!bWasInArrayOrMap || bDestroyEverything))
                    delete &t;

                if (!bParentShouldDestroyEverything)
                    bDestroyEverything = false;
            }
            else if constexpr (std::is_same_v<Variant, TT>)
            {
                if (!bIsContainerElement && (!bWasInArrayOrMap || bDestroyEverything))
                    delete &t;
            }
            else if constexpr (is_specialisation_of<ContainerVariantTemplate, TT>{})
            {
                // A ContainerVariantTemplate is never an element: allocateArrayElements rejects one at compile time,
                // and the container loops below unwrap it before they recurse.
                delete t.v;
                if (!bWasInArrayOrMap || bDestroyEverything)
                    delete &t;
            }
            else if constexpr (is_array_type<TT>)
            {
                bWasInArrayOrMap = true;
                for (auto& a : t)
                    routeDestroy(a, bWasInArrayOrMap, bDestroyEverything, true);
                t.clear();
                if (!bParentIsArrayOrMap)
                    bWasInArrayOrMap = false;

                if (!bIsContainerElement && bDestroyEverything)
                    delete &t;
            }
            else if constexpr (is_map_type<TT>)
            {
                bWasInArrayOrMap = true;
                for (auto& [key, val] : t)
                    routeDestroy(val, bWasInArrayOrMap, bDestroyEverything, true);
                t.clear();
                if (!bParentIsArrayOrMap)
                    bWasInArrayOrMap = false;

                if (!bIsContainerElement && bDestroyEverything)
                    delete &t;
            }
            // The placeholders are the one thing that is never allocated per field: allocateArrayElements points
            // every one of them at the single static behind ignore() or bump(), because neither carries data worth
            // giving an element its own copy of. The condition here used to be an ||, which no TT can fail, so the
            // whole guard did nothing and the statics were fair game for delete.
            else if constexpr (!std::is_same_v<IgnoreType, TT> && !std::is_same_v<BumpType, TT>)
                if (!bIsContainerElement && bDestroyEverything)
                    delete &t;
        }

        template<IsTypeOrStruct TNode>
        static void destroy_i(TNode& t, bool& bWasInArrayOrMap, bool& bDestroyEverything) noexcept
        {
            // Fields, never elements
            routeDestroy(*t.data, bWasInArrayOrMap, bDestroyEverything);
            if (t.next() != nullptr)
                destroy_i(*t.next(), bWasInArrayOrMap, bDestroyEverything);
        }
    };

    // The Type compile-time tree which is used to build the schema
    template<typename T, typename... T2>
    class Type : public TypeDestroy
    {
    public:
        Type() noexcept = default;
        Type(T& t, T2&... args) noexcept
        {
            init(t, args...);
        }

        // Initialise the tail in place rather than building a Type<T2...> from args and copy-assigning it over n.
        // That temporary would construct its own tail, which constructs its own tail, and the assignment then
        // copies the whole chain back down: quadratic in the field count, and every node built twice, to end up
        // storing the same pointers this walk writes directly.
        void init(T& t, T2&... args) noexcept
        {
            data = &t;
            n.init(args...);
        }

        Type<T2...>* next() noexcept
        {
            return &n;
        }

        T* data = nullptr;
        Type<T2...> n{};
    };

    template<typename T>
    class Type<T> : public TypeDestroy
    {
    public:
        Type() noexcept = default;
        Type(T& t) noexcept
        {
            init(t);
        }

        void init(T& t) noexcept
        {
            data = &t;
        }

        constexpr Type<T>* next() noexcept
        {
            return nullptr;
        }

        T* data = nullptr;
    };

    // The Struct compile-time tree that is used for nested structures
    template<typename T, typename... T2>
    class Struct : public Type<T, T2...>
    {
    public:
        Struct() noexcept : Type<T, T2...>() {};
        Struct(T& t, T2&... args) noexcept : Type<T, T2...>(t, args...) {};

        bool bShouldBeFreed = false;
        bool bIsOrigin = false;
    };

    template<typename T>
    class Struct<T> : public Type<T>
    {
    public:
        Struct() noexcept = default;
        Struct(T& t) noexcept : Type<T>(t) {};

        bool bShouldBeFreed = false;
        bool bIsOrigin = false;
    };

    // Allocates a new structure for building inline schemas
    template<typename T, typename... T2>
    Struct<T, T2...>& makeStruct(Struct<T, T2...>&& t) noexcept
    {
        auto* tmp = new Struct<T, T2...>{t};
        return *tmp;
    }

    class Message;

    struct Variant
    {
        std::function<bool(Message&, Iterator&, void**, void*)> parse = [](Message&, Iterator&, void**, void*) -> bool { return true; };
        void* data = nullptr;
    };

    Variant& makeVariant(Variant&& v) noexcept;

    // Since variants can be part of a container it's important that we allow for a dynamic way
    // to allocate these variants but still associate them with some user-defined function.
    // This type allows us to push a variant template that we can allocate for every element
    // of the container
    template<typename T>
    struct ContainerVariantTemplate
    {
        T* t = nullptr;
        Variant* v = nullptr;
    };

    template<typename T>
    ContainerVariantTemplate<T>& associateWithVariant(T& t, Variant& v) noexcept
    {
        auto* tmp = new ContainerVariantTemplate<T>{ &t, &v };
        return *tmp;
    }
}