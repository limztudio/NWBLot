# ADHD language and compiler contracts

> [!NOTE]
> Living specification for the `adhd` language (`.adhd`). `.adhd` sources compile through a unified single-file CPU/GPU pipeline into C++ headers/translation units (`.adhd.h` / `.adhd.cpp`) and Slang shader includes (`.adhd.slangi` when Slang output is enabled for GPU code), with automatic arena management, per-partition member layout optimization, reflection, asset registration, parallel CPU task lowering, GPU compute/graphics/raytracing dispatch, and typed C++ and Slang SDK interop.

---

## 1. Overview & Goals
- **Language Name**: `adhd`
- **File Extension**: `.adhd`
- **Compilation Pipeline**: `.adhd` source -> `core/metascript/adhd` compiler (`nwb_adhd_compiler`) -> generated `.adhd.h` / `.adhd.cpp` C++ source for a normal compile, plus an automatic `.adhd.slangi` Slang shader include (via `GpuPartitionAnalyzer` + `SlangBackend`) when GPU code is present and Slang output is enabled. The generated include embeds GPU-reachable ADHD declarations and includes referenced external Slang headers. Normal CMake targets opt into that output with `EMIT_SLANG`. The compiler also supports optional `--emit-cpp-externs` / `--emit-slang-externs` / `--emit-shader-list` / `--depfile` outputs.
- **Core Guarantees**:
  1. **Automatic arena propagation**: Root arena owners (`[arena]`, `[asset(...)]`, `[subsystem(...)]`, `[component(...)]`, `[system(...)]`) supply persistent storage. Ordinary arena-backed classes borrow their owner's arena automatically, and local temporary allocations borrow a stack-scoped `ScratchArena`. Explicit `*Arena` types are prohibited in `.adhd`.
  2. **Compile-time layout & serialization**: Independent fields in CPU-only classes automatically reorder by alignment and size to minimize padding, while classes GPU-reachable from their defining file (`ClassDecl::isGpuReachableInDefiningFile`) and order-dependent classes preserve declaration order automatically (`ValidateGpuStructAbiLayout` checks shared C++/Slang ABI offsets). `[align(alignment)]` fixes power-of-two ABI alignment while keeping field order; `[serialize]` preserves authored order and generates binary codecs, `.nwb` metadata parsing, and `AssetRef<T>` dependency extraction.
  3. **Explicit mutability, borrowing & lifetime checks**: Mandatory member access specifiers (`public`, `private`, `protected`), parameter modes (`const`, `mut`, `out`, `const borrow`, `mut forward`, `mut copy`; standalone `in` is retired), mandatory `this.` qualification, and compile-time lifetime checks for borrowed views and references.
  4. **Seamless single-file CPU/GPU execution**: Unified `[gpu_kernel]`, `gpu_for` (with optional `[cpu_threshold]`), pipeline classes, and typed bindless handles (`<global/gpu_span.h>` + `impl/graphics/dispatch/gpu_kernel_dispatcher.adhd`) generate Slang shader entrypoints (compiled row-major with scalar layout), type-safe `::b8`-returning C++ dispatch/pipeline structs, and portable CPU fallback runners (`GpuRunCpu` / `GpuRunCpuParallel`).
  5. **Built-in parallel multithreading**: First-class `parallel_for` loops and `parallel` task DAG blocks lowered directly to `Core::CpuTaskScheduler` and `Core::CpuTaskScope`.
  6. **Typed C++ & Slang SDK interop**: Built-in `global/` and `core/` `extern` preludes, optional libclang C++ header import (`nwb::libclang`) and Slang header import (`nwb::slang` / `extern "*.slang"`), automatic `noexcept` inference with operator/alias and Slang interop attributes, and separate `.h`/`.cpp`/`.slang`/`.slangi` boundary files bound via typed `extern` declarations (raw C++ `native` blocks are prohibited).

---

## 2. File Shape, Declarations & Inheritance Model

- **File Layout Conventions**:
  - Filenames use lowercase `snake_case.adhd`, UTF-8 encoding (no BOM), and Windows `CRLF` line endings with a banner (`// limztudio@gmail.com` followed by a 128-slash divider) and a closing 128-slash divider followed by `\r\n\r\n`.
  - Canonical top-to-bottom section order:
    1. `.adhd` `#include` directives (`#include <...>` / `#include "..."`) and optional public domain umbrella `namespace_wrapper MACRO_NAME;`
    2. File-scope `const` compile-time constants and `type` aliases
    3. `enum<SizeType>` and `flag<SizeType>` declarations
    4. `interface` declarations
    5. `class` and `extern` declarations
    6. Top-level free functions, out-of-line `ClassName::methodName` definitions, asset/cook registrations, and file-scope `static_assert` checks
- **`class` (Concrete Data + Methods)**:
  - Unifies C++ `class` and `struct` under `class`.
  - Ordinary `class` declarations are emitted `final` in C++ and cannot inherit from another `class` (composition over inheritance), permitting devirtualized calls and member layout reordering.
  - **Opt-in concrete inheritance (`[extensible]`)**: A non-template `[extensible] class` may serve as a single public authored concrete base for derived classes (`class Derived : Base`). `[extensible]` classes are noncopyable and nonmovable, construct the base before derived fields (forwarding the caller's arena when needed), require a default constructor on the base, support virtual destruction through the base, allow derived access to `public` and `protected` base members, and allow overriding inherited `interface` methods. Mark an intermediate derived class `[extensible]` to permit further derivation.
  - **Implementing `interface`s, `NoCopy` & `MoveOnly`**: A `class` may implement one or more `interface`s, opt into noncopyable/nonmovable semantics via `NoCopy` (`class Widget : IWidget, NoCopy`), or opt into move-only ownership via `MoveOnly` (`class Handle : MoveOnly`). `[arena]`, `[asset(...)]`, `[subsystem(...)]`, and `[system(...)]` classes inherit noncopyable framework bases automatically.
  - **External polymorphic C++ bases**: A class may derive from a direct external polymorphic `extern class` or `interface` and automatically forward matching `mut` or `const borrow` constructor parameters (including implicit conversion operators resolved via libclang) to the base constructor.
  - **Mandatory `override` (No `virtual` Keyword)**: `interface` methods are abstract contracts without `virtual`. Every overriding method in an implementing or derived class must end with `override` (`public void execute()override;`, `public u32 id()const override;`). Omitting `override` on an overridden method, or marking a non-overriding method `override`, is a compile-time error.
- **`interface` (Pure Polymorphic Contract — No Heap Boxing)**:
  - Contains method declarations only (no member fields) and cannot be instantiated by value or heap-boxed. An `interface` may itself inherit one or more base `interface`s (`interface IChild : IBase`).
  - `interface` types are used as:
    1. **Parameters**: `const Base` (`const Base&`) and `mut Base` (`Base&`).
    2. **Template constraints**: `<T : Base>` and `<T : IFirst + ISecond>`.
    3. **Rebindable non-null local references**:
       ```cpp
       interface ICounter{
           u32 count()const;
       }

       class Counter : ICounter{
           public u32 value = 0u;
           public u32 count()const override{ return this.value; }
       }

       u32 ReadSecond(){
           Counter first = Counter();
           Counter second = Counter();
           second.value = 2u;
           mut ICounter selected = first;
           selected = second;
           const ICounter view = selected;
           return view.count();
       }
       ```
- **`enum<SizeType> Name` & `flag<SizeType> Name` (Mandatory Sized Type, Direct Scoped Access)**:
  - Every `enum` and `flag` must specify an underlying integer size via `<SizeType>`:
    ```cpp
    enum<u8> Mode{
        Idle = 0,
        Active = 1,
        kCount
    }

    flag<u32> RenderMask{
        None = 0u,
        Opaque,
        Shadow,
    }
    ```
  - Enumerators are accessed via `Type::Entry` or `var::Entry`. Count sentries must be named `kCount` (using `Count` is a compile error).
  - `flag<SizeType>` auto-shifts uninitialized entries after `0` (`1 << 0`, `1 << 1`, ...) and emits bitwise operators (`|`, `&`, `^`, `~`, `|=`, `&=`, `^=`) automatically. An `enum` lowers to `namespace Name{ enum Enum : SizeType{ ... }; };`; a `flag` uses `enum Flag` in the same namespace shape.
- **`type` (Type Alias)**:
  - Declares a type alias or generic type alias (lowers to C++ `using` / `template<...> using`):
    ```cpp
    type RecordKey = u64;
    type CompareFn = Func<b8(const i32, const i32)>;
    type NameMap<V> = HashMap<Name, V>;
    ```
- **No `namespace`, No `static`, No `native`, & Strict Top-Level Scope**:
  - `.adhd` has no `namespace`, `struct`, `union`, `static`, `template`, `inline`, `noinline`, or `native` keywords (raw C++ `native` blocks are prohibited; place C++ code in separate `.h`/`.cpp` files bound via typed `extern`).
  - Declaring a `class`, `interface`, `enum`, `flag`, `type`, or function inside another type or local block is a compile-time error; all declarations live at top-level file scope, with stateless helpers written as free functions.
  - A public domain umbrella header may declare `namespace_wrapper NWB_IMPL;` once to export its paired C++ `NWB_IMPL_BEGIN` and `NWB_IMPL_END` macros for that target namespace.
- **No Raw Pointers & No `null` (`Optional<T>` / `Expected<T, E>` Only)**:
  - Raw pointers (`*`), address-of (`&`), pointer member access (`->`), `new`, `delete`, `NotNull`, `null`, and `nullptr` are prohibited in `.adhd`.
  - Variables and `const`/`mut` parameters are non-null by construction; member and method access always uses `.` syntax (`obj.field`, `this.method()`).
  - Absence and failure use `Optional<T>` (including `Optional<const T>` / `Optional<mut T>` to borrow existing objects), `Expected<T>` / `Expected<T, E>` (including `Expected<const T>` / `Expected<mut T>`), and `AssetRef<T>`.
- **Compile-Time Checks (`static_assert`)**:
  - File-scope `static_assert(condition, "diagnostic");` (message optional) runs after generated C++ types are complete, supporting:
    - `size_of<T>()`, `align_of<T>()`, `offset_of<T>(field)`, `is_standard_layout<T>()`, `is_trivially_copyable<T>()`
    - `is_nothrow_call<const Mesh, mut usize>(FunctionName)` / `is_nothrow_call(FunctionName)` (`const T` tests const lvalue, `mut T` tests mutable lvalue, unqualified `T` tests rvalue)
    - `is_cpp_constructible<Owner, const Arg>()` / `is_cpp_constructible<Owner>()`

---

## 3. Member Access, Layout, Ownership, Constructors & Operators

- **Mandatory Access Specifiers**:
  - Every field, constructor, destructor, operator, and method inside an authored `class` must begin with `public`, `private`, or `protected` (C++ `public:` section labels are prohibited). Members of an `extern class` default to `public` when no access specifier is written:
    ```cpp
    [component("transform")]
    class TransformComponent{
        public f32x4 position(0.0f, 0.0f, 0.0f, 0.0f);
        public f32x4 rotation(0.0f, 0.0f, 0.0f, 1.0f);
        public f32x4 scale(1.0f, 1.0f, 1.0f, 0.0f);
    }
    ```
  - This [runtime transform](../impl/ecs_scene/component_types.adhd) uses the `component` role. The [scene asset](../impl/assets_scene/component_binary.adhd) implements [`IComponent`](../impl/assets_scene/components.adhd) to read and apply the stored data. Keep the two declarations in their owning modules.
- **Class Layout Modes**:
  - **Default `class`**: Automatically reorders independent fields by descending alignment and size (`32B -> 16B -> 8B -> 4B -> 2B -> 1B`) to minimize padding. Because emitted C++ member order may differ from authored order, do not construct non-`[serialize]` classes with C++ positional aggregate initialization (`Foo{ a, b }`).
  - **Automatic Declaration-Order Preservation**: `[ordered]` is prohibited; the compiler automatically preserves declaration order (constructing in authored order and destructing in reverse order) whenever a class defines a destructor or an out-of-line constructor, is `[extensible]`/polymorphic/role-attributed, has side-effecting field initializers or user-constructed/non-trivial/`NoCopy` members, or references `this` or a sibling field in a field initializer or constructor. Declare an owner before its borrowers; in the leading field assignments of the constructor, a field constructor can borrow an earlier initialized sibling.
  - **`[align(alignment)]`**: Fixes a value record with a power-of-two byte alignment, authored field order, natural member alignment, and tail padding (for C or shader ABI contracts; `[layout(alignment)]` is prohibited). Combinable with `[serialize]`.
  - **`[serialize]`**: Preserves authored field order, emits `#pragma pack(push, 1)` when not combined with `[align(...)]` and when fields do not require over-aligned built-in types, and generates binary serialization, `.nwb` metadata parsing, and `AssetRef<T>` dependency extraction. Cannot be combined with `[arena]`.
  - **No Bitfields**: C-style bitfields (`u8 a : 3;`) are prohibited; use `flag<SizeType>`.
- **Ownership & Peer Access**:
  - **`MoveOnly` & `MoveInto<T>(destination, source)`**: `[move_only]` is prohibited; inherit an ordinary value class from the built-in `MoveOnly` base (`<global/generic.h>`) when it transfers ownership and must prohibit copies. Its fields must support moves, and `MoveOnly` cannot be combined with `NoCopy`, `[arena]`, `[serialize]`, `[align(...)]`, or role attributes. Moving or move-assigning arena-backed values keeps the destination's arena, transferring container storage directly when arenas match. Call `MoveInto<T>(destination, source)` with two `mut` lvalues of type `T` to transfer ownership explicitly after validation.
  - **`[owner_result]`**: Marks an instance method on a mother-arena class whose return value is independently allocated from the receiver's mother arena rather than caller scratch. A local initialized directly from such a call on `this` or an owned field retains that owner arena for its scope; assignment into an existing variable keeps the destination arena.
  - **`[friend(PeerA, PeerB)]`**: Grants one-way access to `private` and `protected` members to named non-template peer classes in the same namespace (even if defined in separate `.adhd` sources).
- **Constructors, Destructors & Initialization**:
  - A class can overload constructors and declare a destructor. Write `public ClassName(){}` for an explicit no-argument constructor with an empty body. For a split implementation, declare the constructor in the class and provide its out-of-line definition.
  - Inline field defaults (`public f32 speed = 1.0f;`) are supported. Initializing the same member both inline and in a constructor is a compile-time error, as is leaving a field uninitialized in a constructor when the compiler cannot default its type.
  - C++ constructor initializer lists (`: m_x(x)`) are prohibited in `.adhd` syntax; assign `this.field = ...;` inside the constructor body (the compiler automatically lifts qualifying leading `this.field = ...;` assignments into C++ member initializers).
- **Operator Overloading & C++ Operator Exports**:
  - Member operators only (`this` is the left-hand side; free/static two-argument operators are prohibited):
    - Allowed: `+`, `-`, `*`, `/`, `%`, `+=`, `-=`, `*=`, `/=`, `%=`, `&`, `|`, `^`, `~`, `<<`, `>>`, `&=`, `|=`, `^=`, `<<=`, `>>=`, `==`, `!=`, `<`, `<=`, `>`, `>=`, `[]`.
    - Forbidden: unary `*`, `->`, unary `&`, `,`, `&&`, `||`, `new`, `delete`, implicit conversion operators.

---

## 4. Parameters, `const`, Control Flow, Exceptions, Diagnostics & Split Methods

- **Parameter Passing Modes**:
  - Authored callable parameters must declare their mode. A typed `extern` parameter may omit its mode, which defaults to `const` (standalone `in` is retired). Authored callables prohibit default parameter values (use overloads); typed `extern` declarations may represent C++ defaults with placeholders such as `= {}`, and parameters after the first default must also have defaults:
    - `const T`: Read-only borrow (`CallTraits<T>::param_type`: value for small scalars/handles/SIMD vectors, `const T&` for larger types).
    - `mut T`: Mutable reference (`T&`); call sites must supply a mutable lvalue.
    - `out T`: Output reference (`T&` in C++, `out T` in Slang; auto-staged write-only captures omit initial upload when unmodified before assignment).
    - `const borrow T name`: Retained read-only reference; generated C++ always passes `const T&` even for small types. Inline constructors infer this automatically when assigning a `const` parameter or its subobject into a retained `const` class field (`NotNull<const T*>`); out-of-line declarations and forwarding wrappers declare `const borrow` explicitly. Callers must pass a directly bindable lvalue with sufficient lifetime.
    - `mut forward T` / `mut copy T`: Used in generic free functions to accept either mutable lvalues or temporaries (`T&&` forwarding) or pass generic/integer parameters by value.
  - **Fallible Return Shape**: Fallible value-producing functions and methods return `Expected<T>` (or `Expected<T, E>`) with `MakeUnexpected(...)` on failure rather than returning `b8` with an output parameter. Reserve `mut` parameters for in-out state mutations or caller-owned reusable buffers.
- **Role of `const`**:
  1. **File-scope constants (`const T s_Name = expr;`)**: Compile-time initializers lower to `inline constexpr`. Other initializers lower to `inline const`, with a lambda where initialization needs a body.
  2. **Immutable local variables (`const T value = expr;` / `const auto value = expr;` / `const borrow T value = expr;`)**: Strictly non-rebindable locals; interfaces, non-copyable lvalues, and eligible unmutated exact-type copyable/arena-backed CPU lvalues auto-borrow cleanly without an extra copy, while `const borrow` binds a live `NotNull<const T*>` (rejected in Slang and global scope).
  3. **Read-only parameter mode (`const T name`) & `const borrow T name`**, plus **`const T` return types**.
  4. **Class fields (`public const T nodes;`)**: GPU handle targets (`GpuBuffer<T>`, `GpuSpan<T>`, `Ptr<T>`, or `Array` of them) keep `const` pointee semantics (`[readonly]` is prohibited); all other `const` class fields normalize to non-null borrowed read-only references (`NotNull<const T*>`).
  5. **Non-type template parameters (`<const usize N>`)**.
  6. **Read-only method qualifier (`public f32 area()const{ ... }`)**: Attached directly to `)` with no space (`)const`, `)const override`).
- **Mandatory `this.` Qualification & Local Initialization**:
  - Inside any class method, every access to a member field or member method must use `this.` (`this.position`, `this.reset()`). Unqualified names resolve only to locals, parameters, constants, or free functions.
  - Initialize locals at declaration unless the value type is self-defaulted or the declaration uses `[groupshared]`. A `[groupshared]` local requires an explicit type and cannot be `const` or have an initializer. Explicit `const borrow` declarations require an initializer.
- **Control Flow & Casting**:
  - Supports `if` / `else if` / `else`, `for`, range-based `for(const auto item : list)` / `for(mut T item : list)`, `while`, `do ... while`, `break;`, `continue;`, and `switch`.
  - Ternary `? :` and `goto` are prohibited.
  - Use [`cast<T>` and `bit_cast<T>`](#numeric-conversion-and-bit-patterns) for explicit conversions. ADHD rejects C-style casts, `as` and `dynamic_cast`.
  - Multiple `switch` labels may share a body. Each body must terminate with `break;`, `return;`, or `continue;` in an enclosing loop. `switch` accepts integers, `enum`s, strings (`String`, `StringView`, `CompactString`, `Name`), and equality-comparable classes.
- **Exception Model (Automatic `noexcept` & Conditional `noexcept`)**:
  - `try`, `catch`, and `throw` statements are prohibited in `.adhd`.
  - Exception specifications (`noexcept` vs unwinding) are decided automatically by the compiler from body analysis, libclang-deduced `extern` noexcept contracts, interface/override contracts, and registered class roles (`[cpp_unwind]` and `noexcept_like(...)` are prohibited).
  - For non-recursive inline generic free functions declared and defined together, the compiler automatically synthesizes conditional `noexcept(...)` clauses from dependent body expressions and copied-parameter destructors.
- **Built-In Diagnostics**:
  - `assert(cond);` / `assert(cond, "msg", ...);` -> `FOUNDATION_ASSERT` / `FOUNDATION_ASSERT_MSG`
  - `[essential] assert(...);` -> `FOUNDATION_FATAL_ASSERT` / `FOUNDATION_FATAL_ASSERT_MSG`
  - `info("msg", ...);` / `[essential] info("msg", ...);` -> `NWB_LOGGER_INFO` / `NWB_LOGGER_ESSENTIAL_INFO`
  - `warning("msg", ...);` / `[essential] warning("msg", ...);` -> `NWB_LOGGER_WARNING` / `NWB_LOGGER_CRITICAL_WARNING`
  - `error("msg", ...);` / `[essential] error("msg", ...);` -> `NWB_LOGGER_ERROR` / `NWB_LOGGER_FATAL`
  - Multiline diagnostic calls with format arguments put the message on its own indented line and each format argument on its own continuation line with a leading comma:
    ```cpp
    void ReportMissingStage(const StringView shaderName, const StringView stageName){
        error(
            "Shader '{}': missing stage '{}'"
            , shaderName
            , stageName
        );
    }
    ```
- **Callables (`Func<...>`) & Lambdas**:
  - `Func<Ret(const A, mut B)>` represents a non-null zero-capture callable (`Func<Bytes, Ret(Args...)>` adds inline capture storage; wrap in `Optional<Func<...>>` when nullable).
  - Lambdas require explicit capture and parameter modes:
    ```cpp
    b8 CountIfCloser(const f32 threshold, const f32 distance, mut u32 hitCount){
        auto filter = lambda[const threshold, mut hitCount](const f32 sample) -> b8{
            if(sample < threshold){
                ++hitCount;
                return true;
            }
            return false;
        };
        return filter(distance);
    }
    ```
  - Capture-flow analysis lowers stateless callables `Func<Ret(Args...)>` to `::InplaceFunction<0u, Ret(Args...)>` (`8` bytes, implicitly convertible to `Ret(*)(Args...)`) and capturing callables `Func<Bytes, Ret(Args...)>` (such as `Func<64u, Ret(Args...)>`) to `::InplaceFunction<Bytes, Ret(Args...)>`. Statically zero-capture `Func<Ret(Args...)>` rejects capturing lambdas.
  - `MetascriptDocument.visitVariable`, `MetascriptValue.visitField`, and `forEachMapEntry` accept lambdas, `Func<...>`, unambiguous non-template free functions, or local aliases whose return type does not need a caller arena.
  - **Last-Use Moves & Compiler-Managed Inlining**: The compiler emits `Move(...)` automatically on eligible last-use values and decides automatically whether generated callables are emitted inline in `.adhd.h` or out-of-line in `.adhd.cpp`.
- **Out-of-Line Methods (No `[modular]`)**:
  - `[modular]` is prohibited; out-of-line methods on non-template classes are decided automatically by the compiler from bodyless method declarations.
  - Out-of-line implementations use `ClassName::methodName` in the declaring file (after the `class`) or in another `.adhd` file that `#include`s it (templated classes/methods define out-of-line implementations in the declaring file).
  - Cross-file `.adhd` dependencies use `#include <...>` / `#include "..."`.

---

### Numeric conversion and bit patterns

Choose the operation by asking what the receiver needs to preserve.

| Expression | Result | Use |
| --- | --- | --- |
| `cast<f32>(0x3f800000u)` | `1065353216.0f` | Convert the unsigned integer to its floating-point value. |
| `bit_cast<f32>(0x3f800000u)` | `1.0f` | Interpret the same 32 bits as an IEEE 754 single. |
| `bit_cast<u32>(-0.0f)` | `0x80000000u` | Preserve the sign bit even though the value compares equal to zero. |

`bit_cast` requires equal byte sizes. For vectors, name the complete destination, for example `bit_cast<f32x4u>(words)` for a `u32x4u` input. Both casts produce a temporary. A `mut` argument needs writable storage.

The [type checker](../core/metascript/adhd/sema/type_checker_expr.cpp) checks size when it knows both layouts. The [BVH reader](../impl/ecs_render/bvh/bvh_common.adhd) uses `bit_cast<u32>` on each fourth lane because it carries an index and flags. [`EcsGraphics.SharedNumericCpuGpuParity`](../tests/unit/ecs_graphics/dispatch/gpu_numeric_parity_cases.adhd) compares the CPU and GPU results, including signed zero and a NaN payload.

## 5. Built-In Types & Library Contracts

### 5.1 Scalar Types & Limits
| `adhd` Type | C++ Type (`global/type.h`) | Size / Align | Description |
| :--- | :--- | :--- | :--- |
| `b8` | `b8` | 1 B | Boolean (`true` / `false`) |
| `i8` / `u8` | `i8` / `u8` | 1 B | 8-bit signed / unsigned integer |
| `i16` / `u16` | `i16` / `u16` | 2 B | 16-bit signed / unsigned integer |
| `i32` / `u32` | `i32` / `u32` | 4 B | 32-bit signed / unsigned integer |
| `i64` / `u64` | `i64` / `u64` | 8 B | 64-bit signed / unsigned integer |
| `isize` / `usize` | `isize` / `usize` | 8 B (64-bit) | Pointer-sized signed / unsigned integer |
| `f16` | `Float16` | 2 B | 16-bit IEEE-754 float |
| `f32` | `f32` | 4 B | 32-bit IEEE-754 float |
| `f64` | `f64` | 8 B | 64-bit IEEE-754 double |
| `void` | `void` | — | Return-only empty type |

Numeric limits use postfix constants `T.min` and `T.max` (e.g., `u32.max`, `f32.min`). C scalar keywords (`bool`, `int`, `float`, `double`, `char`, `short`, `long`, `unsigned`, `signed`) are prohibited.

### 5.2 SIMD Calculation Types vs. Memory Storage Types
- **Calculation / Register Types**:
  - `VectorSingle` (`::SIMDVectorSingle`), `VectorDouble` (`::SIMDVectorDouble`), `MatrixSingle` (`::SIMDMatrix`), `MatrixDouble` (`::SIMDMatrixDouble`). Used for parameters, local math, and return values (lowering inside `Optional`/`Expected` to `::SIMDVectorSingleResult` / `::SIMDVectorDoubleResult`). Rejected in `class` fields, containers, and file-scope `const` declarations.
  - Built-in stack-only aggregate results (`MatrixDecomposition`, etc.) that hold SIMD registers are similarly allowed as locals and `const`/`mut` parameters, not stored in classes or heap containers.
- **Aligned Memory-Layout Types**:
  - `16`-byte aligned: `f32x4` (`Float4`), `i32x4` (`Int4`), `u32x4` (`UInt4`), `f32x3_i32` (`Float3Int`), `f32x3_u32` (`Float3UInt`), `f32x3x4` (`Float34`), `f32x4x4` (`Float44`).
  - `32`-byte aligned: `f64x2` (`Double2`), `f64x3` (`Double3`), `f64x4` (`Double4`), `i64x4` (`Int64x4`), `u64x4` (`UInt64x4`), `f64x3_i64` (`Double3Int`), `f64x3_u64` (`Double3UInt`), `f64x3x3` (`Double33`), `f64x3x4` (`Double34`), `f64x4x4` (`Double44`).
- **Unaligned Memory-Layout Types (`*u`)**:
  - Vectors: `f16x2u`, `f16x4u`, `f32x2u`, `f32x3u`, `f32x4u`, `i32x2u`, `i32x3u`, `i32x4u`, `u32x2u`, `u32x3u`, `u32x4u`, `f64x2u`, `f64x3u`, `f64x4u`, `i64x2u`, `i64x3u`, `i64x4u`, `u64x2u`, `u64x3u`, `u64x4u`.
  - Matrices: `f32x3x3u`, `f32x3x4u`, `f32x4x4u`, `f64x3x3u`, `f64x3x4u`, `f64x4x4u`.
- **Load/Store, Swizzling & Safety**:
  - Construct calculation values via `VectorSingle(storage)` / `VectorDouble(storage)` / `MatrixSingle(storage)` / `MatrixDouble(storage)` (and lane constructors), access lanes `.x`/`.y`/`.z`/`.w` and `.r`/`.g`/`.b`/`.a` or multi-lane swizzles (`v.xyz`, `v.zyx`, `v.xyzw`), and store via `f32x4(v)`, `f32x3u(v)`, `f32x3x4(m)`, etc.
  - Math/SIMD intrinsics (`Min`, `Max`, `Abs`, `Clamp`, `Saturate`, `Floor`, `Ceil`, `Round` [nearest, ties to even], `Sqrt`, `Rsqrt`, `Lerp`, `Dot`, `Cross`, `Length`, `LengthSq`, `Normalize`, `Mul`, `Transpose`, `Inverse` [3x3/4x4], `Determinant`, `MatrixDeterminant`, `MatrixDoubleDeterminant`, `Sin`, `Cos`, `Tan`, `ASin`, `ACos`, `ATan`, `ATan2`, `Exp`, `Exp2`, `Log`, `Log2`, `Pow`, `IsFinite`, `DivideUp`, `AlignUp`, `LowestSetBit` [bit mask `x & -x`], `CountTrailingZeros` [bit index / `firstbitlow`], `CountSetBits`, `ModF`, `MatrixIdentity`, plus checked integer ops and `global/simd/*` collision/quaternion/rect helpers) lower directly.
  - Select the lanes at the call site. Use `Dot(lhs.xy, rhs.xy)` for two lanes, `Dot(lhs.xyz, rhs.xyz)` for three and `Dot(lhs, rhs)` for all four. Reordered swizzles such as `Dot(lhs.xyz, rhs.yzx)` follow the specified order. The same operations apply to both `VectorSingle` and `VectorDouble`.
  - `Dot`, `Length` and `LengthSq` return a scalar. Use `VectorSingle(Dot(lhs.xyz, rhs.xyz))` or `VectorDouble(...)` when another operation needs that value in every lane. `Cross(lhs.xy, rhs.xy)` returns the scalar 2D determinant. `Cross(lhs.xyz, rhs.xyz)` returns a vector with a zero fourth lane.
  - Use `Normalize(v.xyz)`, `Refract(v.xyz, normal.xyz, eta)`, `IsFinite(v.xyz)`, `IsNaN(v.xyz)` and `IsInf(v.xyz)` for the corresponding three-lane operations. The ADHD compiler diagnoses disallowed dimension-suffixed spellings and suggests the swizzled replacement. Native SIMD function names remain available to the C++ backend.
  - `IsFinite(v)` uses integer bit checks (`VectorIsFinite` / `VectorDoubleIsFinite`) so signaling NaNs do not raise `FE_INVALID`, and the compiler emits `#pragma STDC FENV_ACCESS ON` around scopes evaluating SIMD floating-point expressions.

### 5.3 Containers, Strings & Framework Handles
- **Containers** (no C-style `T[N]`):
  - Sequential: `Array<T, Capacity>`, `FixedVector<T, Capacity>`, `Vector<T>`, `ParallelVector<T>`, `ForwardList<T>`, `List<T>`, `Deque<T>`
  - Associative: `Set<T>`, `HashSet<T>`, `ParallelHashSet<T>`, `Map<K, V>`, `HashMap<K, V>`, `ParallelHashMap<K, V>`
  - Queues & utilities: `Queue<T>`, `ParallelQueue<T>`, `ParallelBlockQueue<T, BlockSize>`, `CompressedPair<A, B>`, `FixedIndexMap<K>`
  - Arena-backed containers lower to arena-backed `Container<..., ::ArenaBase>`, rebinding across arenas automatically on construction/assignment. The `Parallel*` aliases select `ContainerDetail::ArenaCacheAlignedAllocator` internally.
- **Views & Implicit Conversions**:
  - `const Span<T>` borrows a readable sequence, and `mut Span<T>` borrows existing elements for in-place mutation. `Vector<T>`, `Array<T, N>`, and `FixedVector<T, N>` convert to spans of their elements.
  - `StringView` (`AStringView`) is a read-only UTF-8 view; `String` and `CompactString` convert implicitly to `StringView`.
- **UTF-8 Strings, Paths & Text Helpers**:
  - Source literals are plain UTF-8 `"..."` (`\xHH`, `\uXXXX`, `\UXXXXXXXX`). `PlatformTextLiteral("text")` produces a static `PlatformStringView` (`::TStringView`) for platform callbacks without `FOUNDATION_TEXT`.
  - Built-in types: `String` (`AString`), `CompactString` (`ACompactString`), `StringView` (`AStringView`), `PlatformStringView` (`::TStringView`), `Name` (`::Name`), `Path` (`::Path`), `TimerDelta` (`::TimerDelta`). Text helpers (`StringFormat`, `StringAppendFormat`, trimming, case-insensitive ASCII checks, numeric/Name parsing, JSON/DOT/UTF-8/grapheme utilities) and filesystem types (`ExecutablePaths`, `DirectoryEntry`, `DirectoryIterator`, `StagedDirectoryPaths`, `StagedFilePairPaths`, `StagedFileWriter`, etc.) are available directly.
- **Handles, Wrappers & Graph Tasks**:
  - `Optional<T>` (including `Optional<const T>` / `Optional<mut T>`), `Expected<T>` / `Expected<T, E>` (with `Failure` default error, including `Expected<const T>` / `Expected<mut T>`), `AssetRef<T>`, `Atomic<T>`, `UniquePtr<T>`, `NotNullUniquePtr<T>`, `RefCountPtr<T>`, `ComponentPool<T>`, `TypedAsset<T>`, `AssetCodec<T>`.
  - `Shared<T>` & `SharedPool`: `pool.make<T>(...)` returns `Expected<Shared<T>>`; `pool.makePrepared<T>(value)` transfers a prepared value (keep its original arena and borrowed dependencies alive until the last `Shared<T>` handle releases).
  - `PlanReservation<Control, Plan>`: Moves ownership of a reservation; call `release()` after acceptance or `discard()` / scope exit to return it.
  - GPU task payloads: `graph.addPayloadTask(desc, Payload(...))`, `graph.addPreparedPayloadTask(desc, payload)`, and `graph.addPayloadTaskFrom(...)` accept payload types implementing `commandRequirements()const` and `record(mut CommandList, const GpuTaskRecordContext)const`, plus optional `accepted(const QueueSubmissionToken)` and `discarded()` (lifecycle-only payloads may omit recording methods).

### 5.4 GPU Resource Handles, Shader Types & Dispatchers
- **Typed Bindless Resource Handles (`<global/gpu_span.h>`)**: `GpuSpan<T>`, `GpuDualSpan<T>`, `GpuBuffer<T>`, `GpuRawBuffer`, `GpuRWRawBuffer`, `GpuDualBuffer<T>`, `GpuDualRawBuffer`, `GpuDualCoherenceState`, `GpuVariantString` (512B `constexpr` case-preserving variant string for `>1024`-combo overflow), `GpuConstant<T>` (lowers to `ScalarDataLayout`), `GpuTexture1D<T>`, `GpuRWTexture1D<T>`, `GpuTexture2D<T>`, `GpuRWTexture2D<T>`, `GpuTexture2DMS<T>`, `GpuTexture2DArray<T>`, `GpuRWTexture2DArray<T>`, `GpuTextureCube<T>`, `GpuTextureCubeArray<T>`, `GpuTexture3D<T>`, `GpuRWTexture3D<T>`, `GpuDualTextureCube<T>`, `GpuSampler`, `GpuSamplerComparison`, `GpuAccelStruct`, `GpuDualAccelStruct`, `Ptr<T>` (`::GpuPtr<T>` in C++, with `GpuCpuPtr<T>` and `GpuConstCpuPtr<T>` host mirrors), `CoopVec<T, N>`, plus CPU software-runner views (`GpuCpuSampler`, `GpuCpuSamplerComparison`, `GpuCpuAccelTriangle`, `GpuCpuAccelStruct`, `GpuCpuTexture1D<T>`, `GpuCpuTexture2D<T>`, `GpuCpuTexture2DMS<T>`, `GpuCpuTexture3D<T>`, `GpuCpuTexture2DArray<T>`, `GpuCpuTextureCube<T>`, `GpuCpuTextureCubeArray<T>`). Handles expose indexed/sampled `.load(...)`, `.store(...)`, `.sample*`, `.gather*`, `.get()`, `.atomic*` and wave-uniform `*Uniform(...)` methods in GPU code. Supported operations omit `NonUniformResourceIndex(...)` when the compiler proves the selector uniform across the wave. The uniform sampling and gathering paths also require a uniform sampler. Lane-varying or unresolved selectors retain nonuniform indexing. The host dispatchers (`impl/graphics/dispatch/gpu_kernel_dispatcher.adhd` and `impl/graphics/dispatch/gpu_graph_resource_collector.adhd`) provide `RegisterGpu*`, `WrapOwnedGpu*`, `CreateOwnedGpu*`, `CreateOwnedGpuDual*` (`GpuOwnedBuffer`, `GpuOwnedTexture`, `GpuOwnedSampler`, `GpuOwnedAccelStruct`, `GpuOwnedRwBuffer`, `GpuOwnedRwTexture`, `GpuGrowingBuffer`, `GpuGrowingRwBuffer`, `GpuOwnedDualBuffer<T>`, `GpuOwnedDualRawBuffer`, `GpuOwnedDualTexture*`), `GpuGraphResourceUseCollector<Capacity>` (`MergeGpuGraphResourceUse`, `MakeGpuGraphResourceUse`), `GpuKernelPipelineCache` / `GpuKernelCommandContext`, `GpuGraphicsPipelineCache` / `GpuGraphicsCommandContext` (`setDeclaredShaderLoader`, `bindDeclaredGraphicsPipeline`, `bindDeclaredMeshletPipeline`), `GpuRayTracingPipelineCache` / `GpuRayTracingCommandContext` (`setDeclaredShaderLoader`, `bindDeclaredRayTracingPipeline`, `GpuRayTracingShaderTableBuilder` `*WithRecord`), `GpuGraphDirectPassTask` / `GpuGraphPassBase`, `GpuGraphComputePass`, `GpuGraphGraphicsPass`, and `GpuGraphRayTracingPass`.
- Half-precision scalars and literals (`f16`, `1.0h`), `VectorHalf`, and the corresponding storage and mask vectors can be used in CPU and GPU code.
- **Shader-Only Types & Intrinsics (`ast/builtin_type_semantics.h`, `sema/builtin_function_tables.h`)**: `ConstantBuffer<T[, Layout]>`, `StructuredBuffer<T[, Layout]>`, `RWStructuredBuffer<T[, Layout]>` (`Std430DataLayout` / `Std140DataLayout` / `ScalarDataLayout`), `ByteAddressBuffer`, `RWByteAddressBuffer`, `Texture*`, `RWTexture*`, `SamplerState`, `SamplerComparisonState`, `RaytracingAccelerationStructure`, `RayDesc`, `BuiltInTriangleIntersectionAttributes`, `RayQuery<Flags>`, `HitObject`, `TraceRay`, `ReportHit`, `IgnoreHit`, `WaveActiveBallot`, `WavePrefixSum`, `QuadRead*`, `OutputVertices<T, N>`, `OutputIndices<T, N>`, `OutputPrimitives<T, N>`, barriers/atomics/wave/derivative/`all`/`any`/`clip` intrinsics, `GpuIndex*`/`GpuLocalIndex*`/`GpuGroupId*`/`GpuGroupIndex`, and `RAY_FLAG_*`/`COMMITTED_*`/`CANDIDATE_*` constants. Ordinary host code rejects these constructs. Generated software runners translate supported thread coordinates, barriers and wave operations.
- **Host GPU Launch & CPU Runner Intrinsics (`sema/builtin_function_tables.h`)**: `GpuDispatch*`, `GpuDispatchGroups*`, `GpuDispatchIndirect*`, `GpuDraw*` (accepting `vertexCount, instanceCount, startVertex, startInstance`), `GpuDrawIndexed*` (accepting `indexCount, instanceCount, startIndex, baseVertex, startInstance`), `GpuDrawIndirect*`, `GpuDrawIndexedIndirect*`, `GpuDispatchMesh*`, `GpuDispatchMeshIndirect*`, `GpuDispatchRays*`, `GpuDispatchRaysIndirect*` (`Gpu*Variant` / `GpuGraph*Variant` strictly require typed variant axis enums — raw string variant names are rejected; direct and batched launches return `b8`; graph/pass dispatches return `Expected<GpuTaskId>`; empty direct launches succeed before binding and bind failures stop dispatch; namespace-qualified targets and call-site template argument deduction supported), `GpuSpecConst`, `GpuSpecConstId`, `GpuBuildSpecializations` (`(target)` or `(target, v0, ...)`), `GpuBuildPipelineDesc`, `GpuBuildFramebufferInfo`, `GpuBuildVertexAttributes` (`(Pipeline[, bufferIndex])`), `GpuBuildRayTracingStateConfig`, `GpuBuildRenderState`, `GpuPackParams`, `GpuParamsByteSize`, `GpuCollectResources`, `GpuWaveSize`, `GpuPipelineStateKey`, `GpuVariantName`, `GpuShaderId`, `GpuDispatchInterface`, `GpuUnregisterCpuInterface`, `GpuClearCpuInterface`, `GpuLoadMaterial`, `MaterialConstantByteSize`, `MaterialPackConstant`, `MaterialUnpackConstant`, `MaterialPackMutable`, `MaterialUnpackMutable`, `MaterialPackMutablePatch`, `MaterialMutableByteSize`, `MaterialLayoutHash`, `GpuRunCpu`, and `GpuRunCpuParallel`.

---

## 6. Arena Memory Management Model

1. **No Explicit `*Arena` Types**:
   - Using `ArenaBase`, `AssetArena`, `CookArena`, `GlobalArena`, `GraphicsArena`, `MetaArena`, `PersistentArena`, `ScratchArena`, or `TelemetryArena` as an authored type or expression is a compile-time error. C++ binding attributes may name these types inside their C++ spelling strings.
2. **Root Owners (`[arena]`, `[asset(...)]`, `[subsystem(...)]`, `[component(...)]`, `[system(...)]`)**:
   - Role attributes (`asset`, `subsystem`, `component`, `system`, `logic`) supply an arena automatically and prohibit explicit `[arena]`. Logic instances borrow the supplied arena.
   - Standalone `[arena]` and `[component("...")]` classes own a `s_ClassArena` (`GlobalArena`).
   - `[asset("...")]` classes derive from `TypedAsset<T>` (or `TypedAsset<T, BaseAssetInterface>`) and allocate from `AssetArena`. Candidate asset locals inside their methods bind to `*this->__adhd_arena` so `this = candidate;` preserves `IAsset` state. A `[subsystem("nickname")]` class implements `ISubsystem`. Its factory constructs it in the subsystem owner arena, and `[subsystem_depends("nickname")]` declares parent subsystem types.
   - `[system("...")]` classes derive from `Core::ECS::ISystem` and forward `__adhd_mother_arena`.
3. **Mother-Arena Borrowing & `[owner_result]`**:
   - Ordinary non-root classes holding arena-backed fields receive a hidden `::NotNull<::ArenaBase*> __adhd_arena` (`uses_leading_arena_t`) and borrow their parent owner's or local caller's arena automatically.
   - Methods marked `[owner_result]` allocate their returned arena-backed snapshot from the receiver's mother arena rather than the caller's scratch arena.
4. **Local `ScratchArena` & Return Arena Forwarding**:
   - Local arena-backed variables, temporaries, and helper calls automatically borrow a stack-scoped `ScratchArena` (`__adhd_scratch`), reclaiming scratch storage when the root scope exits.
   - Functions returning arena-backed values receive a hidden leading `::ArenaBase& __adhd_return_arena` parameter in generated C++ so callers pass either their local scratch arena or a destination owner arena.

---

## 7. Multithreading (`parallel_for` & `parallel`)

- **`parallel_for`**: Accepts index (`parallel_for(usize i = 0u; i < count; ++i)`) and range (`parallel_for(const auto item : list)` / `parallel_for(mut auto item : list)`) forms, lowering to `Core::CpuTaskScope::parallelForChecked`. For parallel ECS view iteration in `.adhd`, chunk `view.candidateCount()` ranges with `parallel_for` and call `view.eachRange(first, last, ...)`.
- **`parallel` & Unified CPU↔GPU DAG Tasks (`parallel` / `gpu_for` / `wait`)**:
  - Named `parallel` task blocks and named `gpu_for` passes on `GpuGraphComputeScope` / `GpuGraphComputePass` share a unified dependency syntax (`gpu_for step(scope, ...) : prep`, `parallel post : step`, `wait(step, post)`), plus `[core(Heavy | Light | Any | MainThread)]` and `[priority(Critical | Normal | Background)]`. `GpuGraphComputeScopeAutoFlushGuard` flushes unsubmitted GPU graph work automatically before `wait(...)` / `CpuTaskScope` joins and binds async GPU→CPU completion & write-back application (`bindTaskCompletion` + `GpuGraphWriteBackBatch::applyEntry`) without manual polling. Raw `GpuTaskGraph` cannot be passed directly to `gpu_for`.
  - Callable dispatch (`parallel workerFn(i, offset);`) evaluates `const` arguments immediately by value on the submitting thread while passing `mut` arguments and captures by reference into `Core::CpuTaskScope`.
- **Prohibition on Manual Scheduler Dispatch**: Calling `submit`, `submitDetached`, `submitChecked`, `submitDetachedChecked`, `submitRepeated`, `parallelFor`, `parallelForChecked`, or `parallelRange` on `CpuTaskScheduler`/`CpuTaskScope`, or calling `parallelEach` on ECS `View`, is prohibited in `.adhd` and rejected by semantic checking (`TypeChecker::checkCallExpr`). Direct scheduler access in `.adhd` is reserved for read-only queries (`isParallelEnabled()`, `workerThreadCount()`, `isComplete(...)`), lifecycle joins (`wait()`), passing scheduler references to C++ runtime APIs, and C++ SDK unit tests bridged through `tests/unit/task/cpu/sdk/submission.{h,adhd}`.
- **Compile-Time Concurrency Rules**: The checker rejects shared mutation of known non-thread-safe containers and non-thread-safe GPU handles (`GpuOwnedDual*`, `GpuSpan`, `GpuBuffer`, `GpuRawBuffer`, `GpuTexture*`, `Ptr<T>`, etc.) across `parallel_for` and concurrent `parallel` blocks. Disjoint slice safety and foreign/C++ aliasing inside external `extern` calls remain the author's responsibility.

---

## 8. Preprocessor & Macro System

- Preprocessing runs before AST parsing, member reordering, and code generation:
  - `#include` resolves `.adhd` files with automatic deduplication (C++ headers come from a sibling header, `[cpp_header("<...>")]` or `extern "<...>"`). In ordinary preprocessing, a macro operand must expand to a quoted or angle-bracket include path.
  - Supports object-like and function-like `#define`, `#undef`, and conditional directives from `#if` through `#endif`, including `#ifdef`, `#ifndef`, `#elif`, and `#else`. Use `defined(...)` in a condition. An active `#error` stops compilation with its message.
  - Macro definitions come from `#define` directives, `--define` / `-D` CLI flags, and CMake `nwb_target_adhd_definitions`. Do not assume C++ target/platform build macros exist in `.adhd` unless explicitly defined for the ADHD pass.

---

## 9. Attributes, GPU Execution & Asset Registration

### Compiler-inferred attributes

- A public shader stage with shader-specific method or parameter attributes, a stage with pipeline state or shader options on its class, or a borrowed stage identifies a GPU pipeline. Omit `[gpu_pipeline]` in these cases. Keep it for a class whose syntax could also describe ordinary CPU methods. Stage names alone never turn a CPU class into a pipeline. Use `[use_stage(Source)]` for a single-stage source and specify a stage only for a multi-stage source. Compute stages cannot be borrowed. Use `[ray_stage("miss")]` only when the method has a different name.
- In compute, mesh and amplification stages, call `GpuIndex3()`, `GpuLocalIndex3()`, `GpuGroupId3()` and `GpuGroupIndex()` for dispatch, local, group and linear local indices; the compiler supplies the system inputs used by the code. Integer raster varyings get flat interpolation automatically. Keep `[nointerpolation]` for floating-point varyings that need flat shading.
- A plain aggregate of public material blocks defines a material interface. Omit `[material_interface]` and `[material_loader]`. The compiler selects a unique free function returning the instance from the context, or the field value from the context and a `u32` byte offset. Mutable field loaders take the instance between the context and offset. Supply an explicit instance when multiple instance loaders are available.
- A physical C++ mirror such as `widget.adhd` uses its sibling `widget.h` for top-level C++ externs and defaults to `::Name`. Omit matching `[cpp_header]` and `[cpp_name]`. Keep explicit mappings for other headers, aliases and qualified names. An `extern registration` uses the same sibling header rule and still needs the macro identifier in `[cpp_name]`. Namespace wrappers, Slang bindings and virtual sources without a physical sibling keep their own binding rules.
- A reflected member implies reflection on its class. Omit `[transient]` on non-public fields outside serialized classes. Omit `[align(N)]` on plain records when natural alignment and field order already match. Keep it when alignment, field order or serialization packing would change.

For example, this class generates a compute pipeline with a 32-thread workgroup. The compiler supplies the dispatch index and keeps the buffer as the only authored parameter.

```adhd
class ClearWords{
    [numthreads(32)]
    public void compute(mut GpuSpan<u32> words){
        const u32 index = GpuIndex();
        if(index < words.size())
            words[index] = 0u;
    }
}
```

### Declaration rules

- **Single-Bracket Rule**: Multiple attributes on a declaration must be comma-separated inside one `[...]` (`[align(16), serialize]`, `[arena, friend(Peer)]`); stacked `[...][...]` blocks are prohibited.
- **Attributes by Declaration Kind**:
  - `class`: `[arena]`, `[extensible]`, `[align(alignment)]`, `[serialize]`, `[reflect]` (prohibited on `[serialize]`, `[asset("...")]`, and `[component("...")]` classes where reflection is automatic, and on `[logic("...")]` and `[subsystem("...")]` classes; reflection also propagates within the same translation unit to plain value classes referenced by reflected fields), `[friend(PeerA, ...)]`, `[gpu_pipeline]` (cannot be combined with other class roles, alignment, or base interfaces; supports templates with `gpu_instantiate` + call-site deduction, `[cpu_threshold(N[, parallel])]` on compute pipelines, `[use_stage(SourcePipe)]` or `[use_stage(SourcePipe, "stage")]` for a multi-stage source (compute stages excluded), declarative `[topology]`/`[raster]`/`[blend]`/`[depth_stencil]`/`[rt_formats]`/`[depth_format]`/`[sample_count]`/`[ray_tracing]`/`[ray_hit_group]` state, and pipeline-level `[shader_define]`. The compiler selects push constants for payloads up to 128 bytes and spills larger payloads), `[material_constant]`, `[material_mutable]`, `[material_context]`, `[material_instance]`, `[asset("type_name")]`, `[subsystem("type_name")]`, `[subsystem_depends("nickname", ...)]`, `[logic("nickname")]`, `[component("type_name")]`, `[system("type_name")]` (`[modular]`, `[ordered]`, `[layout(...)]`, `[move_only]`, and `[slang_struct]` are prohibited; `[arena]` cannot be combined with role attributes)
  - `interface`: `[asset("type_name")]` (`[reflect]` is prohibited on `interface` and `interface` methods; reflection is automatic)
  - `enum` / `flag`: `[reflect]` is prohibited (`enum`/`flag` reflection is automatic)
  - Member field: `[reflect]` (non-`public` fields only; `public` fields reflect automatically and cannot combine `[reflect]` with `[transient]`), `[transient]`, `const` keyword on `GpuBuffer<T>`/`GpuSpan<T>`/`Ptr<T>` (`[readonly]` is prohibited), plus shader stage/layout attributes (`[semantic("...")]`, `[nointerpolation]`, `[noperspective]`, `[centroid]`, `[sample]`, `[globallycoherent]`, `[vertex_stream(N)]`, `[vertex_instanced]`, and `[vertex_format("...")]` when overriding the natural field type; `[vk_location]` and `[row_major]` are prohibited and auto-deduced) on shader structs / stage I/O classes
  - Method / constructor: `[reflect]` (non-`public` regular methods only; prohibited on `public` methods, constructors, destructors, and `interface` methods), `[owner_result]` (`public`/non-`private` methods only; `private` arena-returning methods on arena-bearing classes deduce it automatically), and pipeline stage attributes (`[numthreads(...)]` defaulting to `(64, 1, 1)` for `compute`, `[wavesize(N)]`, `[ray_stage("miss"|"closesthit"|"anyhit"|"intersection"|"callable")]` for multi-shader RT, `[shader_record]` on at most one `const` value-struct parameter without GPU resource handles per ray-tracing stage for inline SBT records, `hull` `[partitioning("...")]`/`[outputtopology("...")]`/`[maxtessfactor(N)]`, `geometry` `[maxvertexcount(N)]`/`[instance(N)]`, `[earlydepthstencil]`, `[return_semantic("...")]`, and per-stage `[shader_define("KEY", "v0", ...)]`; `[domain]`, mesh `[outputtopology]`, `[outputcontrolpoints]`, `[patchconstantfunc]`, `[perprimitive]`, geometry `[point|line|triangle|lineadj|triangleadj]`, tessellation `[topology]`, `ray_tracing(max_payload_size/max_attribute_size)`, `ray_hit_group(procedural)`, vertex input semantics/locations, `SV_Target0` on supported single-target scalar or vector fragment returns, and virtual shader names (`[shader_name]` is prohibited) are decided automatically by the compiler)
  - Free functions & shader globals: `[gpu_kernel]` / `[gpu_kernel(x[, y[, z]])]` (cannot combine with `[numthreads(...)]`; supports templates with `gpu_instantiate` + call-site deduction, `[cpu_threshold(N[, parallel])]`, and `[wavesize(N)]`), `[shader_define("KEY", "v0", ...)]` (`[shader_name]` and `[shader(...)]` are prohibited), `[spec_const]` (`[vk_constant_id]` is prohibited), `[groupshared]`, `[globallycoherent]` (`[vk_binding]` and `[push_constant]` are prohibited)
  - Statements, loops & scheduling: `[essential]` on `assert`/`info`/`warning`/`error`; `[core(...)]`, `[priority(...)]` on `parallel` / `parallel_for`; `[numthreads(x, y, z)]`, `[wavesize(N)]`, `[shader_define(...)]`, `[shader_variant(...)]`, and `[cpu_threshold(N[, parallel])]` on `gpu_for`; `[unroll]` / `[unroll(N)]`, `[force_unroll]` / `[force_unroll(N)]`, `[loop]`, `[branch]`, `[flatten]`
  - `extern`: `[cpp_name("...")]`, `[cpp_header("<...>")]`, `[slang_name("...")]`, `[slang_header("...")]` on `extern` declarations (C++ layout/behavior traits are auto-deduced via libclang)
- **Seamless Single-File CPU/GPU & Shader Cook Contracts**:
  - `GpuPartitionAnalyzer` (`sema/gpu_partition_analyzer.*`) partitions CPU and GPU code paths per `.adhd` file (including standalone GPU helper files with no GPU entrypoints, without manual CMake exclusions), preserving authored field order on classes GPU-reachable from their defining file (`ClassDecl::isGpuReachableInDefiningFile`) and generating both `.adhd.h`/`.adhd.cpp` (`<Kernel>GpuKernel`, `<Pipeline>` with per-stage `s_<Stage>WaveSize` constants defaulting to `0u` and forwarded during pipeline acquisition/binding, `gpu_for` dispatch lowering with line-invariant `GpuFor_<Scope>_<Fn>[_O<n>]_<seq>` names across index/range/indirect/named-DAG forms, `RunCpu*`) and `<stem>.adhd.slangi` (for `[gpu_kernel]`, `gpu_for`, pipeline classes, and shader globals, compiled with `-matrix-layout-row-major` and `-fvk-use-scalar-layout`). Non-`gpu_for` `[gpu_kernel]` functions that invoke group-synchronizing barriers omit automatic out-of-bounds early return (`return` in Slang, `co_return` in `RunCpu`) so full workgroups reach barriers safely; `gpu_for` rejects `*WithGroupSync` barriers. GPU/Slang codegen achieves parity for non-recursive lambdas & `Func<Bytes, R(Args...)>` (`const`/param helpers), mixed SIMD vectors (`f32x3_i32`, `f32x3_u32`, `f64x3_i64`, `f64x3_u64`), mutable + `const` custom `operator[]` (`__subscript` `get`/`set`), `align_of<T>()`, `for(mut x : ...)` & `for(... : GpuSpan<T>)`, `Array<T, N>` `.front()`/`.back()`/`.fill()`/`.at()`, and stateful `GpuDispatchInterface<I>(id, stateBuf, byteOffset, fallback)` + `GpuInterfaceStateByteSize<Impl>()` + `GpuPackInterfaceState`/`GpuUnpackInterfaceState`/`GpuRegisterCpuInterface`. On Slang, `Array<T, N>.at(i)` clamps the unsigned index to the last element. Generated C++ uses the checked `std::array::at()`. `RunCpu` portability covers templated helpers, templated/nested handle-bearing structs and their CPU-portable methods (emitted in `__AdhdCpuStruct_<Name>`), `[spec_const]`, `Ptr<T>` (`GpuCpuPtr<T>` for plain elements and `GpuCpuMappedPtr` for handle-bearing elements), `GpuTexture1D`/`2DMS`/`CubeArray` (`GpuCpuTexture1D`/`2DMS`/`CubeArray`), `GpuBuffer<T>(slot)`, `GpuCpuBindlessTable`/`Scope`, and aligned↔unaligned SIMD vector conversions; `[gpu_kernel]` and compute `[gpu_pipeline]` also support `[cpu_threshold(N[, parallel])]` with `GpuDispatchAuto`/`GpuDispatchAutoVariant` (checking `hasUpstreamGraphDependencies(...)` and `submitCpuCompletedBarrier()`). `gpu_for` supports automatic write-only capture inference (`uploadInitial = false` / `overwriteAll = true`), resident buffer reuse across adjacent graph passes, safe `[cpu_threshold]` via `hasUpstreamGraphDependencies(...)`, and atomic reductions on compatible types. Pure reductions on `b8`, `u32`, `i32`, and `f32` can use wave aggregation, including supported vector lanes. Pure scalar `f16` and `f64` reductions use per-thread atomics. The compiler specializes `gpu_for` in template functions and methods using explicit or deduced call-site arguments. `GpuGraph*` intrinsics auto-stage host containers (`const`/`mut`/`out`) and `GpuConstant<T>`, track indirect buffers (`declareKernelResourcesWithIndirect`/`submitWithIndirect`) + `GpuDual*` indirect adaptation, track `Ptr<T>` (`DeviceAddress`) in `CollectResources`/`GpuTaskGraph`, auto-import `GpuOwnedDual*` via `ensureBufferImported`/`ensureTextureImported`. The compiler rejects provable same-launch resource overlap involving a writable access and emits launch checks for supported unresolved ranges. When emitting Slang (`options.emitSlang`), `CompiledSlangMetadata::gpuDependencies` records files reached from GPU code, include ancestors, injected modules, resolved Slang files, and files that define macros. Graphics cooking uses these dependencies for `<cache>/shader_gpu_deps/*.deps` and `shader_dependencies.list`. `ShaderHotReloader` discovers dependencies from source includes, programmatic modules, and implementations for referenced interface dispatch tables. It fingerprints each watched file once per poll, including dependencies shared by multiple shaders. A same-size edit triggers a content check even if the timestamp stays unchanged. Self-contained variants skip recompilation when the lowered Slang and compiler inputs are unchanged. When `--no-emit-slang` is set, `SlangBackend::CheckPortability` still runs. During C++ compilation, command-line macro definitions fix their matching `[shader_define]` axes. For each entry, the compiler checks all combinations of the remaining axes when there are at most 32 combinations or only one varying axis. Larger multi-axis sets receive pairwise coverage. The compiler also checks the `--mesh-emulation-define` compute shadow branch when required.
  - Use `GpuOwnedDualBuffer<T>.borrowSpan()`, `.borrowBuffer()` or `GpuOwnedDualRawBuffer.borrowRaw()` to pass a non-owning `GpuDualSpan<T>`, `GpuDualBuffer<T>` or `GpuDualRawBuffer`. Copies share the owner's synchronization state. CPU runners, direct and graph dispatches, `gpu_for` and CPU indexing acquire the appropriate view. Keep the owner and its allocation alive and stable until all users finish. Constructing a pair from a GPU handle and a host span or accessing `.cpu` or `.gpu` directly leaves synchronization to the caller.
  - On devices with separate queue families, the graph scheduler respects the previous owner of each exclusive buffer range or texture subresource on first use. It prefers graphics for isolated uploads and color clears without routing hints or an initial owner so a later graphics readback can reuse them. If a task requires a different family, declare a queue ownership handoff.
  - The `EcsGraphics.SharedIntegerCpuGpuParity` test compares CPU and Vulkan results for a 136-byte spill block and for inline parameters when `ShaderInt8` is available. Without `ShaderInt8`, the inline case checks automatic CPU fallback. `EcsGraphics.BorrowedDualCpuGpuTransitions` exercises CPU writes, graph dispatch and CPU readback through copied views.
  - CPU interface registration records whether the compiler can generate state packing and unpacking for the implementation. Calls with a state buffer need that layout and a default constructor. If no eligible implementation is available, the call uses its declared fallback. Calls without a state buffer can still use a registered instance.
  - Generated graphics descriptors emit resolved raster, depth/stencil, and blend state, including both stencil faces and alpha-to-coverage. Vertex attributes include the instancing flag. Graphics descriptors include patch control points. Mesh descriptors omit that field. Mesh index elements must resolve to `u32`, `u32x2u` or `u32x3u` for points, lines or triangles respectively. Ray-tracing descriptors require all declared feature flags.
  - Command contexts used for host staging provide resident-resource queries and pending write-back checks. Failed launches discard newly staged write-backs and preserve reused entries. Automatic dispatch reads the graphics device profile and accounts for pending uploads from owned buffers and textures.
  - After `flushAsync()` and `waitIdle()` on a [compute scope](../impl/graphics/dispatch/gpu_kernel_dispatcher.adhd), `applyPendingWriteBacks(true)` applies the results and retains compatible buffer pairs for the next dispatch. The active span and descriptor are bound anew. A consumer can first use [`claimCompletedSpan<T>`](../impl/graphics/dispatch/gpu_write_back.adhd) on the write-back batch to take a completed readback in place of the ordinary host copy. This requires the exact destination and length and succeeds once. Finish using the mapped values before the next dispatch on that scope.
  - On a direct command context, an empty dispatch grid skips staging and succeeds. A failed dispatch skips host write-back. `GpuDispatchAuto` compares the full grid size against the CPU threshold, including grids with 2³² or more invocations. A `RunCpuWith` scheduler can receive multiple batches for these grids.
  - Packed push constants follow the shader's scalar field offsets. The generated C++ parameter block rounds its size up to a multiple of four bytes and preserves stronger alignment requirements. The shader reads 8-bit and 16-bit parameters from 32-bit words at their CPU byte offsets, including fields in nested structures and arrays. These bindings work without Vulkan `storagePushConstant8` or `storagePushConstant16`. The shader's arithmetic still needs device support for the types it uses. Spilled fixed arrays also use word loads.
  - `FloorLog2` follows Slang's `firstbithigh`. It returns the index of the highest set bit for positive values and the highest clear bit for negative signed values. Zero and signed `-1` return all bits set in the input type. `ReverseBits`, `CountSetBits` and `CountTrailingZeros` operate on the input's full bit width. `CountTrailingZeros(0)` returns that width.
  - Shader cook metadata is authored directly in `.adhd` using `[shader_define]`. The compiler derives virtual shader names from source paths and entry points, and the cooker selects Slang optimization. `[shader_name]`, `[shader_opt]`, and `[no_param_spill]` are rejected. `ShaderMetadataExtractor` in `shader_metadata.*` emits C++ variant selectors and feeds the generated `adhd_shaders.list`. Code-owned shaders do not require standalone `.nwb` metadata files.
- **Asset Runtime & Cooking Declarations**:
  - Standalone and family asset registration: `register_asset Type using Registrar;` at file scope using `AssetCodecRegistration<Codec>`, `TypedAssetRegistration<Base, Type, Codec>` (or authored alias), `CompositeRootRegistration<Type>`, `NonStandaloneAssetRegistration<Type>`, or cook-side `FamilyCookRegistration<Family, Member, Codec, Policy>`.
  - Framework cook entry points and codecs are registered explicitly via typed `register_asset` / `CookEntryRegistry` registrations (free-function cook attributes are prohibited).
  - **Framework Registration Macros**: `extern registration MacroAlias(arg0, arg1);` with a sibling header and `[cpp_name("C_MACRO")]` allows file-scope `registration MacroAlias(Label, Callback);` (e.g., `NWB_ADHD_GTEST` / `NWB_ADHD_GTEST_F` in `tests/common/gtest_macros.adhd`).

---

## 10. C++ Interop: Typed `extern` Preludes & Header Importers

- **Typed `extern` Declarations**:
  - `extern enum`, `extern flag`, `extern class`, `extern` functions/templates, `extern const`, `extern type`, `extern interface`, and `extern registration` bind C++ and Slang APIs into `.adhd` type checking using inferred sibling bindings, `[cpp_header("<...>")]` / `[cpp_name("...")]` and/or `[slang_header("...")]` / `[slang_name("...")]`. C++ type and callable traits (`self_defaulted`, `small_value`, `borrow_view`, `binary_serializable`, `brace_init`, `equality_switch`, `non_thread_safe`, arena constructor mode, copy/assignability, `abstract`, `polymorphic_base`, `scratch_arena`, byte-view/platform-literal masks, and `noexcept`) are automatically deduced via libclang.
  - **Built-in Preludes & On-Demand Headers**: The compiler follows explicit `#include` lists in `export_global_prelude.adhd` and `export_core_prelude.adhd` to load and parse built-in declarations. It also uses `constexpr` shader tables (`ast/builtin_type_semantics.h`, `sema/builtin_function_tables.h`). Semantic analysis tracks referenced unshadowed symbols (`requiredGlobalHeaders`) so generated headers include only the headers actually used, while GPU codegen emits Slang `#include` directives from `[slang_header("...")]` / imported `.slang` modules into `<stem>.adhd.slangi`. User declarations always shadow built-in exports.
- **Authoring Boundary**:
  - Raw C++ `native` blocks are prohibited in `.adhd`. Put third-party declarations used from ADHD in `3rd_parties/<package>/adhd/` with any required native adapters and a local `CMakeLists.txt`. Register the bridge with `nwb_declare_adhd_binding`. Follow the [third-party update policy](../.helper/3rd_parties.md#12-adhd-bridges) for every upgrade.
  - Platform and entry-point adapters remain with their owning subsystems. Bind their APIs through typed `extern` declarations such as [frame runtime context](../core/frame/runtime_context.adhd) and [tool console I/O](../utilities/cli/tool_cli.adhd). The [logger](logger.md) implements its client, server, telemetry and crash-report workflows in ADHD.
- **libclang C++ & Slang Header Importers (`core/metascript/adhd/clang/`, `core/metascript/adhd/slang/`)**:
  - `--cpp-header`, `--cpp-include-dir`, `--cpp-define`, `--cpp-arg`, and `--emit-cpp-externs` parse C++ headers using the vendored static libclang (`3rd_parties/libclang`, with LLVM in `3rd_parties/llvm`), translate supported declarations into pointer-free `extern` `.adhd` AST nodes (respecting pointer-free, arena, and container mapping rules in `cpp_header_importer_internal.h`), and optionally emit generated `.adhd` `extern` sources. Generated declarations use the imported entry header. The dependency file also tracks its transitive includes so implementation changes trigger recompilation.
  - `extern "*.slang"` / `extern "*.slangi"` (and `--slang-header`, `--slang-include-dir`, `--slang-define`, `--emit-slang-externs`) import native Slang declarations via vendored `nwb::slang` (`3rd_parties/slang/`).

---

## 11. Templates & Generics

- Generic parameters are written inline in `<...>` without `template<typename ...>`:
  ```cpp
  class Pair<T, U>{
      public T first;
      public U second;
      public void reset(const T defaultFirst, const U defaultSecond);
  }

  void Pair<T, U>::reset(const T defaultFirst, const U defaultSecond){
      this.first = defaultFirst;
      this.second = defaultSecond;
  }
  ```
- **Interface Constraints**: Multiple constraints separate with `+` (`<T : IComponent + IValidator>`).
- **Compile-Time Value Parameters**: `<T, const usize Capacity>`.
- **Generic Free Function Exceptions**: For eligible generic free functions, the compiler synthesizes conditional `noexcept(...)` from dependent expressions and copied-parameter destruction. Methods, separate declarations, constrained type parameters and injected scratch, task or caller-arena state use their own exception analysis.
- **Per-Instantiation Layout & Reflection**: Each concrete template instantiation computes its own member layout. Code generation emits reflection tables when serialization or reflection requests them or the asset role requires them.

---

## 12. Compiler Architecture, CLI & Build Integration

1. **Shared Foundation & `.nwb` Evaluation (`core/metascript/`)**:
   - `global.*`, `arena_names.*`, `lexer.*`, `parser_cursor.*`, `preprocessor.*`, `preprocessor_includes.*`, `preprocessor_macro_expander.*`, `preprocessor_eval.cpp`, `preprocessor_semantics.h`, `attribute_parser.*`, `literal_decoder.*`, `value.*`, `operation_validator.*`, `expression_parser.*`, `statement_parser.*`, `parser.*`, and their companion `.adhd` `extern` bindings (plus `CMakeLists.txt` and `readme.md`).
2. **`adhd` Compiler Library (`core/metascript/adhd/`)**:
   - **Entry & Centralized Tables**: `compiler.h` / `compiler.cpp`, `global.h`, `bridge_utils.h`, `cache_utils.h`, `material_metadata.h` / `material_metadata.cpp`, `shader_metadata.h` / `shader_metadata.cpp`, `ast/{keyword,operator,contract,builtin_type}_semantics.h`, `sema/builtin_{type,function}_tables.h`, `codegen/cpp/simd_builtin_tables.h`, plus `export_global_prelude.adhd` and `export_core_prelude.adhd`.
   - **AST (`ast/`)**: `ast_common.*`, `ast_clone.h`, `ast_extern_format.h`, `ast_types.h`, `ast_expr.*`, `ast_stmt.*`, `ast_decl.h`, `builtin_type_semantics.h`, `contract_semantics.h`, `keyword_semantics.h`, `operator_semantics.h`.
   - **C++ Importer (`clang/`)**: `cpp_header_importer.h`, `cpp_header_importer.cpp`, `cpp_header_importer_internal.h`, `cpp_header_importer_type_mapper.cpp`, `cpp_header_importer_record_builder.cpp`, `cpp_header_importer_formatter.cpp`, `cpp_extern_trait_resolver.*`.
   - **Slang Importer (`slang/`)**: `slang_runtime.*`, `slang_header_importer.*`, `slang_extern_resolver.*`, `slang_type_mapper.*`.
   - **Parser (`parser/`)**: `type_parser.*`, `expr_parser.*`, `stmt_parser.*`, `stmt_parser_special.cpp`, `decl_parser.*`, `decl_parser_class.cpp`, `decl_parser_callable.cpp`.
   - **Semantic Analysis & Layout (`sema/`)**: `symbol_table.*`, `const_eval.*`, `type_utils.*`, `type_comparator.*`, `type_resolver.*`, `type_substitution.*`, `type_layout_analyzer.*`, `concrete_type_analyzer.*`, `asset_type_analyzer.*`, `declaration_dependency_analyzer.*`, `template_instantiation_collector.h`, `borrow_lifetime_analyzer.*`, `last_use_move_analyzer.*`, `lambda_capture_analyzer.*`, `lambda_expression_checker.*`, `callable_argument_checker.*`, `constructor_argument_checker.*`, `callable_declaration_linker.*`, `callable_overload_selector.*`, `callable_template_deduction.*`, `binary_expression_checker.*`, `local_variable_checker.*`, `return_statement_checker.*`, `type_checker.*` / `type_checker_*.cpp`, `exception_spec_analyzer.*`, `gpu_partition_analyzer.*`, `layout_optimizer.*`, `layout_instantiation.cpp`, `parallel_graph.*`.
   - **Code Generation (`codegen/`)**: shared declaration partitioning (`codegen_common.*`), plus peer backend subdirectories:
     - **C++ Backend (`codegen/cpp/`)**: `cpp_backend.*`, `cpp_portability_checker.*`, `codegen_symbols.h`, `cpp_type_emitter.*`, `gpu_launch_emitter.*`, `header_preamble_emitter.*`, `header_emitter.*`, `header_emitter_decl.cpp`, `header_emitter_class.cpp`, `logic_reflection_emitter.*`, `subsystem_reflection_emitter.*`, `binary_serialization_emitter.*`, `constructor_argument_emitter.*`, `builtin_call_emitter.*`, `reflection_emitter.*`, `reflection_emitter_nwb.cpp`, `nwb_reflection_emitter.h`, `parallel_statement_emitter.h`, `switch_statement_emitter.*`, `simd_*`, `source_emitter.*`, `source_emitter_*.cpp`.
     - **Slang Backend (`codegen/slang/`)**: `slang_backend.*`, `slang_semantics.h`, `slang_portability_checker.*`, `slang_type_emitter.*`, `slang_expr_emitter.*`, `slang_stmt_emitter.*`, `slang_decl_emitter.*`.
3. **Pipeline Compiler Tool (`pipeline/adhd_compiler/`)**:
   - `global.h`, `compile.h` / `compile.cpp`, `output_transaction.h` / `output_transaction.cpp` (typed `AdhdStagedOutput` atomic staged writes with backup rollback), and `module.cpp` for shared command-line configuration and compile dispatch. The public `main.cpp` and `bootstrap.cpp` define their console entry points.
   - **CLI Options**: positional `input` or `--input`, `--input-list` (file containing one input path per line), `-o`/`--output`, `-I`/`--include-dir`, `-D`/`--define`, `--namespace`, `--namespace-map`, `--depfile`, `--cpp-header`, `--cpp-include-dir`, `--cpp-define`, `--cpp-arg`, `--emit-cpp-externs`, `--slang-header`, `--slang-include-dir`, `--slang-define`, `--emit-slang-externs`, `--emit-shader-list`, `--no-emit-slang`, `--reserved-shader-define`, `--mesh-emulation-define`, `--namespace-preamble`, `--interface-dispatch`, `--gpu-instantiate`, `--emit-only-programmatic-gpu`. A normal compile runs unified single-file CPU/GPU partitioning (`GpuPartitionAnalyzer`), emits `.adhd.h`/`.adhd.cpp` (with `<Kernel>GpuKernel` / `<Pipeline>` dispatch wrappers and `gpu_for` lowering), and automatically emits `<stem>.adhd.slangi` (tracked in `--depfile`) whenever GPU code is present unless `--no-emit-slang` is passed (which runs `SlangBackend::CheckPortability` plus non-default `[shader_define]` and `--mesh-emulation-define` compute shadow checks without emitting Slang text).
   - **Shader list mode**: `--emit-shader-list` without `--output` publishes the shader list and optional depfile without generating C++ or Slang sources.
   - **`--depfile` Safety**: Rejects paths containing tabs or newlines, unsupported punctuation, leading `~`, trailing `:` or `\`, or `\` immediately before `#`, `:`, or `$`, keeping existing outputs untouched on error.
   - **Minimal Constant-Unit Preambles**: Files containing only literal `Name` constants or only literal/simple-arithmetic scalar, boolean, or `StringView` constants emit minimal global headers rather than full core preambles.
4. **CMake Build Integration (`configuration/Targets.cmake`)**:
   - `nwb_target_adhd_sources(<target> [BOOTSTRAP] [SMOKE_SHADERS] [NO_SHADERS] [EMIT_SLANG] [NAMESPACE "NWB::..."] SOURCES ...)`: Uses the pre-logger compiler when `BOOTSTRAP` is set. Otherwise it invokes `nwb_adhd_compiler`. Both modes process batches of up to 48 `.adhd` sources per output directory with generated depfiles and `--no-emit-slang` (or omits `--no-emit-slang` and tracks generated `.adhd.slangi` outputs when `EMIT_SLANG` is specified for consumers such as tests compiling real SPIR-V with Slang), emits `.adhd.h` / `.adhd.cpp` under `${CMAKE_BINARY_DIR}/adhd_gen/<target>/`, attaches public header and private source dependencies, tracks `_NWB_CORE_PRELUDE_ADHD_FILES` (`global/**/*.adhd`, `core/**/*.adhd`) and `nwb_impl_adhd_headers` (via `NWB_ADHD_HEADER_BUNDLE` / `NWB_ADHD_HEADER_EXPORT_BUNDLE`), and automatically registers non-smoke `.adhd` sources in `_NWB_ADHD_SHADER_CANDIDATE_FILES` (`SMOKE_SHADERS` populates `_NWB_ADHD_SMOKE_SHADER_CANDIDATE_FILES`; `NO_SHADERS` or `NWB_ADHD_EXCLUDE_FROM_SHADER_DISCOVERY` opts out without per-file exclusion lists).
   - `nwb_target_adhd_definitions(<target> ...)`: Adds compile definitions to both the C++ target and `NWB_ADHD_DEFINITION_ARGUMENTS` (`--define=...`).
   - `nwb_finalize_adhd_namespaces()`: Emits `${CMAKE_BINARY_DIR}/adhd_namespaces.txt` mapping `.adhd` sources to target namespaces so cross-module includes resolve exact C++ namespaces (call before `nwb_finalize_adhd_shaders()`).
   - `nwb_finalize_adhd_shaders()`: Writes sorted unique candidate and include-dir files, emits `${CMAKE_BINARY_DIR}/adhd_shader_includes.list`, invokes `nwb_adhd_compiler --emit-shader-list` to produce `${CMAKE_BINARY_DIR}/adhd_shaders.list` (target `nwb_adhd_shader_list`) and `${CMAKE_BINARY_DIR}/adhd_smoke_shaders.list` (target `nwb_adhd_smoke_shader_list`), and wires dependencies onto `_NWB_ADHD_SHADER_LIST_CONSUMERS` and `_NWB_ADHD_SMOKE_SHADER_LIST_CONSUMERS`; supporting helpers include `nwb_register_adhd_reserved_shader_define`, `nwb_set_adhd_mesh_emulation_define`, `nwb_register_adhd_namespace_preamble`, and `nwb_register_shader_hot_reload_include_dir`.
