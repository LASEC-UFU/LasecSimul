// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace lasecsimul {
/** Owner-thread FIFO for observations, independent of peripheral registers.
 * Four fixed payload pages: tail, read cache, I/O scratch and drain rollback.
 * Backlog beyond RAM uses a private temporary file; consumed prefixes are
 * compacted before further spills. This is not a durable recording format.
 * reserve() must precede any producer operation which can complete frames.
 * I/O failures preserve queued bytes and do not accept the new producer byte.
 * A drain transaction rolls back all pops if reading/formatting its RPC fails.
 * Transport receipt/ACK after an RPC is outside this queue's contract. */
class MonitorByteQueue {
public:
    static constexpr size_t pageBytes=8192;
    static constexpr size_t payloadMemoryBytes=4*pageBytes;
    static constexpr uint64_t compactThreshold=1024*1024;
    struct FileOps {
        void* context;
        std::FILE* (*open)(void*);
        bool (*seek)(void*,std::FILE*,uint64_t);
        size_t (*read)(void*,std::FILE*,uint8_t*,size_t);
        size_t (*write)(void*,std::FILE*,const uint8_t*,size_t);
        bool (*flush)(void*,std::FILE*);
        void (*close)(void*,std::FILE*) noexcept;
    };
    static FileOps defaultFileOps() noexcept;
    explicit MonitorByteQueue(FileOps operations=defaultFileOps());
    ~MonitorByteQueue();
    MonitorByteQueue(const MonitorByteQueue&)=delete;
    MonitorByteQueue& operator=(const MonitorByteQueue&)=delete;
    void reserve(size_t additional);
    void push(uint8_t);
    bool pop(uint8_t&);
    void beginDrain();
    void commitDrain();
    void rollbackDrain() noexcept;
    void clear() noexcept;
    uint64_t size()const noexcept{return m_size;}
    uint64_t fileExtent()const noexcept{return m_diskEnd;}
    uint64_t spills()const noexcept{return m_spills;}
    uint64_t compactions()const noexcept{return m_compactions;}
    bool fileOpen()const noexcept{return m_file!=nullptr;}
private:
    FileOps m_ops;
    std::FILE* m_file=nullptr;
    std::array<uint8_t,pageBytes> m_tail{},m_head{},m_scratch{},m_savedHead{};
    size_t m_tailStart=0,m_tailCount=0,m_headStart=0,m_headCount=0;
    uint64_t m_size=0,m_diskBegin=0,m_diskEnd=0,m_spills=0,m_compactions=0;
    bool m_draining=false;
    struct Cursor {size_t tailStart,tailCount,headStart,headCount;uint64_t size,diskBegin;} m_saved{};
    void compact();
    void loadHead();
    void releaseEmptyFile() noexcept;
    void seek(std::FILE*,uint64_t);
    void read(std::FILE*,uint8_t*,size_t);
    void write(std::FILE*,const uint8_t*,size_t);
    [[noreturn]] static void fail(const char*);
};
}
