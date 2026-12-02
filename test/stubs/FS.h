#pragma once

// Замена FS.h в RAM. Разбор JSON читает буфер; LittleFS.open делит буфер с томом.
#include "Print.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <memory>
#include <string>
#include <vector>

enum SeekMode : uint8_t { SeekSet = 0, SeekCur = 1, SeekEnd = 2 };

namespace ram_fs_fault {
inline bool shortWrite{false};
}

class File : public Stream {
public:
    File() = default;
    File(const char* data, size_t n) { assign(data, n); }
    explicit File(const char* text) { assign(text, text ? strlen(text) : 0); }

    void assign(const void* data, size_t n) {
        if (!data || n == 0) data_ = std::make_shared<std::string>();
        else data_ = std::make_shared<std::string>(static_cast<const char*>(data), n);
        pos_ = 0;
        open_ = true;
        writable_ = false;
        isDir_ = false;
        dirChildren_.reset();
        dirIndex_ = 0;
        name_.clear();
    }

    // Буфер уже лежит в карте тома (открытие LittleFS).
    static File adopt(const std::shared_ptr<std::string>& data, bool writable) {
        File f;
        f.data_ = data;
        f.pos_ = 0;
        f.open_ = static_cast<bool>(data);
        f.writable_ = writable && f.open_;
        f.isDir_ = false;
        return f;
    }

    struct DirChild {
        std::string path;
        std::shared_ptr<std::string> data;
        bool isDir{false};
    };

    static File adoptDir(const char* path, std::vector<DirChild> children) {
        File f;
        f.open_ = true;
        f.isDir_ = true;
        f.name_ = path ? path : "";
        f.dirChildren_ = std::make_shared<std::vector<DirChild>>(std::move(children));
        f.dirIndex_ = 0;
        return f;
    }

    size_t write(uint8_t c) override {
        if (ram_fs_fault::shortWrite) {
            ram_fs_fault::shortWrite = false;
            return 0;
        }
        if (!open_ || !writable_ || !data_) return 0;
        data_->push_back(static_cast<char>(c));
        return 1;
    }
    size_t write(const uint8_t* buffer, size_t size) override {
        if (ram_fs_fault::shortWrite) {
            ram_fs_fault::shortWrite = false;
            return 0;
        }
        if (!open_ || !writable_ || !data_ || size == 0 || !buffer) return 0;
        data_->append(reinterpret_cast<const char*>(buffer), size);
        return size;
    }
    using Print::write;

    int available() override {
        if (!open_ || !data_ || pos_ >= data_->size()) return 0;
        const size_t n = data_->size() - pos_;
        return n > 0x7FFFFFFFu ? 0x7FFFFFFF : static_cast<int>(n);
    }
    int read() override {
        if (!open_ || !data_ || pos_ >= data_->size()) return -1;
        return static_cast<uint8_t>((*data_)[pos_++]);
    }
    int peek() override {
        if (!open_ || !data_ || pos_ >= data_->size()) return -1;
        return static_cast<uint8_t>((*data_)[pos_]);
    }

    size_t read(uint8_t* out, size_t n) {
        if (!out || !open_ || !data_ || pos_ >= data_->size() || n == 0) return 0;
        size_t c = data_->size() - pos_;
        if (c > n) c = n;
        memcpy(out, data_->data() + pos_, c);
        pos_ += c;
        return c;
    }

    size_t readBytes(char* buffer, size_t length) { return read(reinterpret_cast<uint8_t*>(buffer), length); }

    size_t size() const { return data_ ? data_->size() : 0; }
    void close() { open_ = false; }

    bool seek(uint32_t pos, SeekMode mode = SeekSet) {
        if (!open_ || !data_) return false;
        size_t target = pos;
        if (mode == SeekCur) target = pos_ + pos;
        else if (mode == SeekEnd) target = data_->size() + pos;
        if (target > data_->size()) return false;
        pos_ = target;
        return true;
    }

    bool isDirectory() const { return isDir_; }
    const char* name() const { return name_.c_str(); }

    File openNextFile() {
        if (!open_ || !isDir_ || !dirChildren_) return File();
        if (dirIndex_ >= dirChildren_->size()) return File();
        const DirChild& c = (*dirChildren_)[dirIndex_++];
        File child;
        child.open_ = true;
        child.name_ = c.path;
        child.isDir_ = c.isDir;
        child.data_ = c.data;
        child.pos_ = 0;
        child.writable_ = false;
        return child;
    }

    explicit operator bool() const { return open_; }

private:
    std::shared_ptr<std::string> data_;
    size_t pos_{0};
    bool open_{false};
    bool writable_{false};
    bool isDir_{false};
    std::shared_ptr<std::vector<DirChild>> dirChildren_;
    size_t dirIndex_{0};
    std::string name_;
};

// База для LittleFS: FsManager::webFs() возвращает FS&.
class FS {};
