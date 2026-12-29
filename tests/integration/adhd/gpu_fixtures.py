def make_mock_spec_guard_cpp() -> str:
    return (
        "struct MockSpecGuard final{\n"
        "    ::u32* popCounter = nullptr;\n"
        "    explicit MockSpecGuard(::u32* p = nullptr)noexcept : popCounter(p){}\n"
        "    MockSpecGuard(const MockSpecGuard&) = delete;\n"
        "    MockSpecGuard& operator=(const MockSpecGuard&) = delete;\n"
        "    MockSpecGuard(MockSpecGuard&& o)noexcept : popCounter(o.popCounter){ o.popCounter = nullptr; }\n"
        "    MockSpecGuard& operator=(MockSpecGuard&& o)noexcept{\n"
        "        if(this != &o){\n"
        "            if(popCounter) ++(*popCounter);\n"
        "            popCounter = o.popCounter;\n"
        "            o.popCounter = nullptr;\n"
        "        }\n"
        "        return *this;\n"
        "    }\n"
        "    ~MockSpecGuard(){ if(popCounter) ++(*popCounter); }\n"
        "};\n\n"
    )


def make_mock_wb_handles_cpp(prefix: str, *, include_bool: bool = True) -> str:
    parts = [
        "template<typename T>\n",
        f"struct {prefix}WbHandle final{{\n",
        "    ::GpuSpan<T> span{};\n",
        "    ::u32 entryIndex = 0u;\n",
        "    ::b8 reused = false;\n",
        "    ::b8 valid = false;\n",
        "    ::b8 uploadInitial = true;\n",
        "};\n\n",
    ]
    if include_bool:
        parts.extend([
            f"struct {prefix}BoolWbHandle final{{\n",
            "    ::GpuSpan<::u32> span{};\n",
            "    ::u32 entryIndex = 0u;\n",
            "    ::b8 reused = false;\n",
            "    ::b8 valid = false;\n",
            "    ::b8 uploadInitial = true;\n",
            "};\n\n",
        ])
    return "".join(parts)


def make_mock_resident_methods_cpp(forward_to: str = "") -> str:
    if forward_to:
        return (
            f"    template<typename T>\n"
            f"    ::GpuSpan<T> findResidentSpan(const ::Span<const T> s)const noexcept{{ return {forward_to}findResidentSpan<T>(s); }}\n"
            f"    template<typename T>\n"
            f"    ::GpuBuffer<T> findResidentBuffer(const ::Span<const T> s)const noexcept{{ return {forward_to}findResidentBuffer<T>(s); }}\n"
            f"    ::GpuRawBuffer findResidentRaw(const ::Span<const ::u8> s)const noexcept{{ return {forward_to}findResidentRaw(s); }}\n"
            f"    template<typename T>\n"
            f"    ::b8 hasPendingWriteBack(const ::Span<const T> s)const noexcept{{ return {forward_to}hasPendingWriteBack<T>(s); }}\n"
            f"    ::b8 hasPendingWriteBackRaw(const ::Span<const ::u8> s)const noexcept{{ return {forward_to}hasPendingWriteBackRaw(s); }}\n"
        )
    return (
        "    template<typename T>\n"
        "    ::GpuSpan<T> findResidentSpan(const ::Span<const T>)const noexcept{ return {}; }\n"
        "    template<typename T>\n"
        "    ::GpuBuffer<T> findResidentBuffer(const ::Span<const T>)const noexcept{ return {}; }\n"
        "    ::GpuRawBuffer findResidentRaw(const ::Span<const ::u8>)const noexcept{ return {}; }\n"
        "    template<typename T>\n"
        "    ::b8 hasPendingWriteBack(const ::Span<const T>)const noexcept{ return false; }\n"
        "    ::b8 hasPendingWriteBackRaw(const ::Span<const ::u8>)const noexcept{ return false; }\n"
    )


def make_mock_resident_methods_adhd() -> str:
    return (
        "    public GpuSpan<T> findResidentSpan<T>(const Span<T> s)const{ return GpuSpan<T>(0xffffffffu, 0u); }\r\n"
        "    public GpuBuffer<T> findResidentBuffer<T>(const Span<T> s)const{ return GpuBuffer<T>(0xffffffffu); }\r\n"
        "    public GpuRawBuffer findResidentRaw(const Span<u8> s)const{ return GpuRawBuffer(0xffffffffu); }\r\n"
        "    public b8 hasPendingWriteBack<T>(const Span<T> s)const{ return false; }\r\n"
        "    public b8 hasPendingWriteBackRaw(const Span<u8> s)const{ return false; }\r\n"
    )


def make_mock_resident_adhd() -> str:
    return (
        "    GpuSpan<T> findResidentSpan<T>(const Span<T> s)const;\r\n"
        "    GpuBuffer<T> findResidentBuffer<T>(const Span<T> s)const;\r\n"
        "    GpuRawBuffer findResidentRaw(const Span<u8> s)const;\r\n"
        "    b8 hasPendingWriteBack<T>(const Span<T> s)const;\r\n"
        "    b8 hasPendingWriteBackRaw(const Span<u8> s)const;\r\n"
    )


def make_mock_wb_handles_adhd(header: str, prefix: str, *, include_bool: bool = True) -> str:
    parts = [
        f'[cpp_header("{header}"), cpp_name("::{prefix}WbHandle")]\r\n',
        f"extern class {prefix}WbHandle<T>{{ GpuSpan<T> span; b8 valid; b8 uploadInitial; }}\r\n",
    ]
    if include_bool:
        parts.extend([
            f'[cpp_header("{header}"), cpp_name("::{prefix}BoolWbHandle")]\r\n',
            f"extern class {prefix}BoolWbHandle{{ GpuSpan<u32> span; b8 valid; b8 uploadInitial; }}\r\n",
        ])
    return "".join(parts)


MOCK_RENDER_STATE_CPP = (
    "enum class MockRasterFillMode : u32{ Solid = 1u, Wireframe = 2u };\n"
    "enum class MockRasterCullMode : u32{ None = 0u, Front = 1u, Back = 2u };\n"
    "enum class MockComparisonFunc : u32{ LessOrEqual = 1u, GreaterOrEqual = 2u, Equal = 3u, NotEqual = 4u, Less = 5u, Always = 6u };\n"
    "enum class MockStencilOp : u32{ Keep = 1u, Zero = 2u, Replace = 3u, IncrementAndClamp = 4u, Invert = 5u, DecrementAndWrap = 6u };\n"
    "enum class MockBlendFactor : u32{ Zero = 0u, One = 1u, SrcAlpha = 2u, InvSrcAlpha = 3u };\n"
    "enum class MockBlendOp : u32{ Add = 1u };\n"
    "enum class MockColorMask : u8{ None = 0u, Red = 1u, Green = 2u, Blue = 4u, Alpha = 8u, All = 15u };\n"
    "struct MockStencilOpDesc final{\n"
    "    MockStencilOp failOp = MockStencilOp::Keep;\n"
    "    MockStencilOp depthFailOp = MockStencilOp::Keep;\n"
    "    MockStencilOp passOp = MockStencilOp::Keep;\n"
    "    MockComparisonFunc stencilFunc = MockComparisonFunc::Equal;\n"
    "};\n"
    "struct MockRasterState final{\n"
    "    MockRasterFillMode fillMode = MockRasterFillMode::Solid;\n"
    "    MockRasterCullMode cullMode = MockRasterCullMode::Back;\n"
    "    bool frontCounterClockwise = false;\n"
    "    bool depthClipEnable = true;\n"
    "    i32 depthBias = 0;\n"
    "    f32 depthBiasClamp = 0.0f;\n"
    "    f32 slopeScaledDepthBias = 0.0f;\n"
    "};\n"
    "struct MockDepthStencilState final{\n"
    "    bool depthTestEnable = true;\n"
    "    bool depthWriteEnable = true;\n"
    "    MockComparisonFunc depthFunc = MockComparisonFunc::LessOrEqual;\n"
    "    bool stencilEnable = false;\n"
    "    u8 stencilReadMask = 0xffu;\n"
    "    u8 stencilWriteMask = 0xffu;\n"
    "    u8 stencilRefValue = 0u;\n"
    "    bool dynamicStencilRef = false;\n"
    "    MockStencilOpDesc frontFaceStencil{};\n"
    "    MockStencilOpDesc backFaceStencil{};\n"
    "};\n"
    "struct MockBlendTarget final{\n"
    "    bool blendEnable = false;\n"
    "    MockBlendFactor srcBlend = MockBlendFactor::One;\n"
    "    MockBlendFactor destBlend = MockBlendFactor::Zero;\n"
    "    MockBlendOp blendOp = MockBlendOp::Add;\n"
    "    MockBlendFactor srcBlendAlpha = MockBlendFactor::One;\n"
    "    MockBlendFactor destBlendAlpha = MockBlendFactor::Zero;\n"
    "    MockBlendOp blendOpAlpha = MockBlendOp::Add;\n"
    "    MockColorMask colorWriteMask = MockColorMask::All;\n"
    "};\n"
    "struct MockBlendState final{\n"
    "    bool alphaToCoverageEnable = false;\n"
    "    std::array<MockBlendTarget, 8u> targets{};\n"
    "};\n"
    "struct MockRenderState final{\n"
    "    MockRasterState rasterState{};\n"
    "    MockDepthStencilState depthStencilState{};\n"
    "    MockBlendState blendState{};\n"
    "};\n"
)
