// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/generic.h>
#include <global/sync.h>
#include <global/containers.h>
#include <global/array.h>
#include <global/fixed_vector.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace MyExt{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Contract : public ::NoCopy{
public:
    virtual ~Contract()noexcept = default;


public:
    [[nodiscard]] virtual ::b8 probe()const = 0;
};

struct VariadicSink{
    ::u32 count = 0u;


public:
    template<typename... Args>
    [[nodiscard]] ::b8 pushAny(Args&&...){ return true; }
};

class Abs{
public:
    virtual ~Abs()noexcept = default;


public:
    virtual void ping() = 0;
};

struct BorrowViewPair{
    ::AStringView first;
    ::AStringView second;
};

struct BorrowRefHolder{
    const ::u32& target;
    explicit BorrowRefHolder(const ::u32& value)noexcept
        : target(value)
    {}
};

struct MutableSample{
    mutable ::u32 counter = 0u;
};

template<typename ArenaT>
struct SyncGuardedVector{
    ::Futex lock;
    ::Vector<::u32, ArenaT> items;

    explicit SyncGuardedVector(ArenaT& arena)noexcept
        : items(arena)
    {}
};

template<typename ArenaT>
struct UnsyncVectorHolder{
    ::Vector<::u32, ArenaT> items;

    explicit UnsyncVectorHolder(ArenaT& arena)noexcept
        : items(arena)
    {}
};

inline constexpr ::usize s_FixtureFixedCapacity = 5u;

struct FixedCapFixture{
    ::Array<::u32, s_FixtureFixedCapacity * 2u> values;
    ::FixedVector<::u32, s_FixtureFixedCapacity + 3u> items;
};

template<typename T>
class PhysicsVector{
public:
    T value = T{};
};

struct NonContainerVectorHolder{
    PhysicsVector<::f32> vel;
};

template<::ArenaLike AllocT>
[[nodiscard]] inline ::b8 ConstrainedArenaProbe(AllocT& alloc, const ::u32 x)noexcept{
    (void)alloc;
    return x != 0u;
}

template<typename FakeArenaT>
[[nodiscard]] inline ::b8 UnconstrainedFakeArenaProbe(FakeArenaT& target, const ::u32 x)noexcept{
    (void)target;
    return x != 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void ExtOpaque();
void ExtNothrow()noexcept;
[[nodiscard]] inline ::AStringView ExtBorrowSubstr(::AStringView text)noexcept{ return text.substr(0u); }

struct ExtObj{
    void opaqueMethod();
    void safeMethod()const noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

