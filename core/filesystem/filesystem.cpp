// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "filesystem.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<usize> IFilesystem::readWholeFile(const Name& virtualPath, const FileReadBuffer& buffer)const{
    const auto size = fileSize(virtualPath);
    if(!size)
        return MakeUnexpected(size.error());
    if(*size > static_cast<u64>(Limit<usize>::s_Max)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Filesystem: file exceeds the runtime buffer limit"));
        return MakeUnexpected(Failure{});
    }

    const auto destination = buffer.prepare(static_cast<usize>(*size));
    if(!destination)
        return MakeUnexpected(destination.error());
    return readRange(virtualPath, 0u, *destination);
}

Optional<b8> IFilesystem::visitWholeFile([[maybe_unused]] const Name& virtualPath, [[maybe_unused]] const FileVisitor& visitor)const{
    return {};
}

Expected<FileCursor> IFilesystem::openFile(const Name& virtualPath)const{
    if(!fileExists(virtualPath))
        return MakeUnexpected(Failure{});
    return FileCursor{ .filesystem = this, .virtualPath = virtualPath };
}

Expected<usize> IFilesystem::readFile(FileCursor& cursor, void* data, const usize bytes)const{
    if(cursor.filesystem != this)
        return MakeUnexpected(Failure{});
    const auto bytesRead = readFile(cursor.virtualPath, cursor.offset, bytes, data);
    if(!bytesRead)
        return bytesRead;
    if(*bytesRead > bytes || static_cast<u64>(*bytesRead) > Limit<u64>::s_Max - cursor.offset)
        return MakeUnexpected(Failure{});
    cursor.offset += static_cast<u64>(*bytesRead);
    return bytesRead;
}

void IFilesystem::closeFile(FileCursor& cursor)const noexcept{
    if(cursor.filesystem == this)
        cursor = {};
}

b8 IFilesystem::writeFilesDeferred(const Span<const DeferredWriteItem> items){
    for(const auto& item : items){
        if(!writeBytes(item.virtualPath, item.bytes, true))
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

