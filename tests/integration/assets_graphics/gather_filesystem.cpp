// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <pipeline/asset_gatherer/filesystem_registry.h>

#include <global/filesystem/staged_file_writer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GatherFilesystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SingleFileFilesystem final : public Core::Filesystem::IFilesystem{
public:
    explicit SingleFileFilesystem(Core::Alloc::GlobalArena& arena, const b8 allowWrites = true)
        : m_output(arena)
        , m_bytes(arena)
        , m_allowWrites(allowWrites)
    {}

    virtual b8 mount(const Core::Filesystem::VolumeMountDesc& desc)override{
        if(desc.usage != Core::Filesystem::VolumeUsage::CookWrite || !desc.createIfMissing || desc.volumeName.view() != "graphics")
            return false;
        m_output = desc.mountDirectory / "project.bin";
        return true;
    }
    virtual b8 unmount()override{
        if(!m_flushed || !StagedFileWriter(m_output).writeBinaryAtomic(m_bytes))
            return false;
        m_output.clear();
        return true;
    }
    virtual b8 mounted()const override{ return !m_output.empty(); }
    virtual b8 writable()const override{ return mounted() && m_allowWrites; }
    virtual b8 writeFileDeferred(const Name& path, const void* data, const usize bytes)override{
        if(!writable() || m_path || !path || (bytes && !data))
            return false;
        m_path = path;
        m_bytes.resize(bytes);
        if(bytes)
            FOUNDATION_MEMCPY(m_bytes.data(), m_bytes.size(), data, bytes);
        return true;
    }
    virtual b8 flush()override{
        m_flushed = mounted() && m_path && EnsureDirectories(m_output.parentPath()).has_value();
        return m_flushed;
    }
    virtual u64 fileCount()const override{ return m_path ? 1u : 0u; }
    virtual b8 fileExists(const Name& path)const override{ return m_path && m_path == path; }
    virtual Expected<u64> fileSize(const Name& path)const override{
        if(!fileExists(path))
            return MakeUnexpected(Failure{});
        return m_bytes.size();
    }
    virtual Expected<usize> readFile(const Name&, u64, usize, void*)const override{ return MakeUnexpected(Failure{}); }
    virtual b8 seekFile(Core::Filesystem::FileCursor&, i64, Core::Filesystem::FileSeekOrigin::Enum)const override{ return false; }
    virtual b8 writeFile(const Name&, const void*, usize)override{ return false; }
    virtual b8 removeFile(const Name&)override{ return false; }
    virtual void reserveFileCapacity(usize)override{}


private:
    Path m_output;
    Core::Assets::AssetBytes m_bytes;
    Name m_path;
    const b8 m_allowWrites;
    b8 m_flushed = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static Expected<UniquePtr<Core::Filesystem::IFilesystem>> MakeSingleFileFilesystem(Core::Alloc::GlobalArena& arena, const Core::Filesystem::VolumeMountDesc&){
    return MakeUnique<SingleFileFilesystem>(arena);
}

static Expected<UniquePtr<Core::Filesystem::IFilesystem>> MakeReadOnlyFilesystem(Core::Alloc::GlobalArena& arena, const Core::Filesystem::VolumeMountDesc&){
    return MakeUnique<SingleFileFilesystem>(arena, false);
}

static Expected<UniquePtr<Core::Filesystem::IFilesystem>> FailCreation(Core::Alloc::GlobalArena&, const Core::Filesystem::VolumeMountDesc&){
    return MakeUnexpected(Failure{});
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static const Pipeline::AssetGatherer::FilesystemRegistration s_EmptySnapshot("empty-snapshot", [](const Core::Assets::AssetFilesystemWriteRequest& request){
    return request.files.empty();
});

NWB_REGISTER_GATHER_FILESYSTEM("single", MakeSingleFileFilesystem)
NWB_REGISTER_GATHER_FILESYSTEM("unavailable", FailCreation)
NWB_REGISTER_GATHER_FILESYSTEM("read-only", MakeReadOnlyFilesystem)
NWB_REGISTER_GATHER_FILESYSTEM("ambiguous", MakeSingleFileFilesystem)
NWB_REGISTER_GATHER_FILESYSTEM("ambiguous", FailCreation)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

