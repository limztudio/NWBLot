// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/coroutine.h>
#include <global/simplemath.h>
#include <global/simd/type.h>
#include <global/simd/vector_arithmetic.h>
#include <global/simd/vector_compare.h>
#include <global/simd/vector_select.h>

#include <bit>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    template<typename WaveMask>
    struct CpuBarrierAwaiter final{
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)const noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 2u;
            s.waitKey.reset();
            s.waitAwaiter = nullptr;
            s.resolveWave = nullptr;
        }
        void await_resume()const noexcept{}
    };

    template<typename WaveMask>
    struct CpuFirstLaneAwaiter final{
        u32 lane; CpuWaveKey key; b8 result = false;
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            const u32 first = static_cast<u32>(::std::countr_zero(readyMask));
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuFirstLaneAwaiter* a = static_cast<CpuFirstLaneAwaiter*>(awaiters[li]);
                a->result = (a->lane == first);
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        b8 await_resume()const noexcept{ return result; }
    };

    template<typename WaveMask>
    [[nodiscard]] inline CpuFirstLaneAwaiter<WaveMask> WaveFirstLane(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key)noexcept{
        (void)w;
        return CpuFirstLaneAwaiter<WaveMask>{ lane, key };
    }

    template<int Mode, typename WaveMask>
    struct CpuWaveBoolAwaiter final{
        u32 lane; CpuWaveKey key; u8 pred; u32 resultU32 = 0u; b8 resultBool = false; UInt4 resultBallot = UInt4(0u, 0u, 0u, 0u);
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask trueMask = 0u;
            WaveMask m = readyMask;
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                if(static_cast<const CpuWaveBoolAwaiter*>(awaiters[li])->pred != 0u)
                    trueMask |= (static_cast<WaveMask>(1u) << li);
            }
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuWaveBoolAwaiter* a = static_cast<CpuWaveBoolAwaiter*>(awaiters[li]);
                if constexpr(Mode == 0)
                    a->resultU32 = static_cast<u32>(::std::popcount(trueMask));
                else if constexpr(Mode == 1){
                    const WaveMask bm = (li == 0u) ? WaveMask(0u) : (trueMask & ((static_cast<WaveMask>(1u) << li) - static_cast<WaveMask>(1u)));
                    a->resultU32 = static_cast<u32>(::std::popcount(bm));
                }
                else if constexpr(Mode == 2)
                    a->resultBool = static_cast<b8>(trueMask == readyMask);
                else if constexpr(Mode == 3)
                    a->resultBool = static_cast<b8>(trueMask != 0u);
                else{
                    const u64 mask64 = static_cast<u64>(trueMask);
                    a->resultBallot = UInt4(static_cast<u32>(mask64 & 0xffffffffull), static_cast<u32>(mask64 >> 32u), 0u, 0u);
                }
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            (void)lane;
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        auto await_resume()const noexcept{
            if constexpr(Mode == 0 || Mode == 1)
                return resultU32;
            else if constexpr(Mode == 4)
                return resultBallot;
            else
                return resultBool;
        }
    };

    template<int Mode, typename WaveMask>
    [[nodiscard]] inline CpuWaveBoolAwaiter<Mode, WaveMask> WaveBoolOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const bool pred)noexcept{
        (void)w;
        return CpuWaveBoolAwaiter<Mode, WaveMask>{ lane, key, pred ? u8(1u) : u8(0u) };
    }

    template<typename WaveMask, typename CleanT>
    struct CpuWaveReadFirstAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            const u32 first = static_cast<u32>(::std::countr_zero(readyMask));
            const CleanT v = static_cast<const CpuWaveReadFirstAwaiter*>(awaiters[first])->val;
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                static_cast<CpuWaveReadFirstAwaiter*>(awaiters[li])->result = v;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadFirstAwaiter<WaveMask, RemoveCVRef_T<ValT>> WaveReadFirst(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = RemoveCVRef_T<ValT>;
        (void)w; (void)lane;
        return CpuWaveReadFirstAwaiter<WaveMask, CleanT>{ key, val };
    }

    template<u32 WaveSize, typename WaveMask, typename CleanT>
    struct CpuWaveReadAtAwaiter final{
        CpuWaveKey key; CleanT val; u32 targetLane; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuWaveReadAtAwaiter* a = static_cast<CpuWaveReadAtAwaiter*>(awaiters[li]);
                if(a->targetLane < WaveSize && (readyMask & (static_cast<WaveMask>(1u) << a->targetLane)) != 0u)
                    a->result = static_cast<const CpuWaveReadAtAwaiter*>(awaiters[a->targetLane])->val;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, RemoveCVRef_T<ValT>> WaveReadAt(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 targetLane)noexcept{
        using CleanT = RemoveCVRef_T<ValT>;
        (void)w; (void)lane;
        return CpuWaveReadAtAwaiter<WaveSize, WaveMask, CleanT>{ key, val, targetLane };
    }

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, RemoveCVRef_T<ValT>> QuadReadAcross(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 laneXorMask)noexcept{
        return WaveReadAt<WaveSize, WaveMask>(w, lane, key, val, lane ^ laneXorMask);
    }

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, RemoveCVRef_T<ValT>> QuadReadLane(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 quadLane)noexcept{
        return WaveReadAt<WaveSize, WaveMask>(w, lane, key, val, (lane & ~3u) | (quadLane & 3u));
    }

    template<int Op, typename CleanT>
    inline void ApplyWaveCombine(CleanT& acc, const CleanT& cur)noexcept{
        const auto applyScalar = [](auto& a, const auto& b)noexcept{
            using S = RemoveCVRef_T<decltype(a)>;
            if constexpr(Op == 0 || Op == 5 || Op == 8)
                a = static_cast<S>(a + b);
            else if constexpr(Op == 1 || Op == 6 || Op == 9){
                if(b < a)
                    a = b;
            }
            else if constexpr(Op == 2 || Op == 7 || Op == 10){
                if(b > a)
                    a = b;
            }
            else if constexpr(Op == 3){
                if constexpr(IsIntegral_V<S>)
                    a = static_cast<S>(a | b);
            }
            else if constexpr(Op == 4){
                if constexpr(IsIntegral_V<S>)
                    a = static_cast<S>(a & b);
            }
            else if constexpr(Op == 11 || Op == 12)
                a = static_cast<S>(a * b);
            else if constexpr(Op == 13){
                if constexpr(IsIntegral_V<S>)
                    a = static_cast<S>(a ^ b);
            }
        };
        static_assert(Op >= 0 && Op <= 13, "Unsupported WaveCombine Op");
        if constexpr(IsSame_V<CleanT, SIMDVectorSingle>){
            if constexpr(Op == 0)
                acc = VectorAdd(acc, cur);
            else if constexpr(Op == 1)
                acc = VectorMin(acc, cur);
            else if constexpr(Op == 2)
                acc = VectorMax(acc, cur);
            else if constexpr(Op == 3)
                acc = VectorOrInt(acc, cur);
            else if constexpr(Op == 4)
                acc = VectorAndInt(acc, cur);
            else if constexpr(Op == 5 || Op == 8)
                acc = VectorAddInt(acc, cur);
            else if constexpr(Op == 6)
                acc = VectorMinInt(acc, cur);
            else if constexpr(Op == 7)
                acc = VectorMaxInt(acc, cur);
            else if constexpr(Op == 9)
                acc = VectorMinUInt(acc, cur);
            else if constexpr(Op == 10)
                acc = VectorMaxUInt(acc, cur);
            else if constexpr(Op == 11)
                acc = VectorMultiply(acc, cur);
            else if constexpr(Op == 12)
                acc = VectorMultiplyInt(acc, cur);
            else if constexpr(Op == 13)
                acc = VectorXorInt(acc, cur);
        }
        else if constexpr(IsSame_V<CleanT, SIMDVectorDouble>){
            if constexpr(Op == 0)
                acc = VectorDoubleAdd(acc, cur);
            else if constexpr(Op == 1)
                acc = VectorDoubleMin(acc, cur);
            else if constexpr(Op == 2)
                acc = VectorDoubleMax(acc, cur);
            else if constexpr(Op == 3)
                acc = VectorDoubleOrInt(acc, cur);
            else if constexpr(Op == 4)
                acc = VectorDoubleAndInt(acc, cur);
            else if constexpr(Op == 5 || Op == 8)
                acc = VectorDoubleAddInt(acc, cur);
            else if constexpr(Op == 6)
                acc = VectorDoubleMinInt(acc, cur);
            else if constexpr(Op == 7)
                acc = VectorDoubleMaxInt(acc, cur);
            else if constexpr(Op == 9)
                acc = VectorDoubleMinUInt(acc, cur);
            else if constexpr(Op == 10)
                acc = VectorDoubleMaxUInt(acc, cur);
            else if constexpr(Op == 11)
                acc = VectorDoubleMultiply(acc, cur);
            else if constexpr(Op == 12)
                acc = VectorDoubleMultiplyInt(acc, cur);
            else if constexpr(Op == 13)
                acc = VectorDoubleXorInt(acc, cur);
        }
        else if constexpr(requires{ acc.x; acc.y; }){
            applyScalar(acc.x, cur.x);
            applyScalar(acc.y, cur.y);
            if constexpr(requires{ acc.z; })
                applyScalar(acc.z, cur.z);
            if constexpr(requires{ acc.w; })
                applyScalar(acc.w, cur.w);
        }
        else{
            applyScalar(acc, cur);
        }
    }

    template<int Op, typename CleanT>
    [[nodiscard]] inline CleanT WavePrefixIdentity()noexcept{
        static_assert(Op >= 0 && Op <= 13, "Unsupported WaveCombine Op");
        if constexpr(Op == 0 || Op == 5 || Op == 8){
            if constexpr(IsSame_V<CleanT, SIMDVectorSingle>)
                return VectorZero();
            else if constexpr(IsSame_V<CleanT, SIMDVectorDouble>)
                return VectorDoubleZero();
            else
                return CleanT{};
        }
        else{
            if constexpr(IsSame_V<CleanT, SIMDVectorSingle>){
                if constexpr(Op == 11)
                    return VectorReplicate(1.0f);
                else
                    return LoadInt(UInt4U(1u, 1u, 1u, 1u));
            }
            else if constexpr(IsSame_V<CleanT, SIMDVectorDouble>){
                if constexpr(Op == 11)
                    return VectorDoubleReplicate(1.0);
                else
                    return VectorDoubleSetInt(1ull, 1ull, 1ull, 1ull);
            }
            else if constexpr(requires(CleanT c){ c.x; c.y; }){
                CleanT out{};
                out.x = static_cast<RemoveCVRef_T<decltype(out.x)>>(1);
                out.y = static_cast<RemoveCVRef_T<decltype(out.y)>>(1);
                if constexpr(requires{ out.z; })
                    out.z = static_cast<RemoveCVRef_T<decltype(out.z)>>(1);
                if constexpr(requires{ out.w; })
                    out.w = static_cast<RemoveCVRef_T<decltype(out.w)>>(1);
                return out;
            }
            else
                return static_cast<CleanT>(1);
        }
    }

    template<int Op, typename WaveMask, typename CleanT>
    struct CpuWaveReduceAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask m = readyMask;
            const u32 first = static_cast<u32>(::std::countr_zero(m));
            CleanT acc = static_cast<const CpuWaveReduceAwaiter*>(awaiters[first])->val;
            m &= ~(static_cast<WaveMask>(1u) << first);
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                ApplyWaveCombine<Op>(acc, static_cast<const CpuWaveReduceAwaiter*>(awaiters[li])->val);
            }
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                static_cast<CpuWaveReduceAwaiter*>(awaiters[li])->result = acc;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<int Op, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReduceAwaiter<Op, WaveMask, RemoveCVRef_T<ValT>> WaveReduceOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = RemoveCVRef_T<ValT>;
        (void)w; (void)lane;
        return CpuWaveReduceAwaiter<Op, WaveMask, CleanT>{ key, val };
    }

    template<int Op, typename WaveMask, typename CleanT>
    struct CpuWavePrefixAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            CleanT acc = WavePrefixIdentity<Op, CleanT>();
            WaveMask m = readyMask;
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                CpuWavePrefixAwaiter* a = static_cast<CpuWavePrefixAwaiter*>(awaiters[li]);
                a->result = acc;
                ApplyWaveCombine<Op>(acc, a->val);
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<int Op, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWavePrefixAwaiter<Op, WaveMask, RemoveCVRef_T<ValT>> WavePrefixOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = RemoveCVRef_T<ValT>;
        (void)w; (void)lane;
        return CpuWavePrefixAwaiter<Op, WaveMask, CleanT>{ key, val };
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

