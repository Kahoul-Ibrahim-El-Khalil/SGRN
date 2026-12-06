#include <sgrn/s7shell/script/ScriptDataBlock.hpp>
#include <sgrn/s7shell/script/ScriptHexTable.hpp>

#include <fmt/format.h>
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace sgrn::s7shell::shell
{

namespace
{

std::string formatHexDump(std::string_view t_label, size_t t_base_offset, const uint8_t* tp_data, size_t t_size, bool t_show_offset) {
    std::string out;
    if (t_show_offset) {
        out += fmt::format("Hex Dump of {} (offset 0x{:04X}, {} bytes):\n", t_label, t_base_offset, t_size);
    } else {
        out += fmt::format("Hex Dump of {} ({} bytes):\n", t_label, t_size);
    }
    for (size_t i = 0; i < t_size; i += 16) {
        out += fmt::format("{:04X}  ", t_base_offset + i);
        for (size_t j = 0; j < 16; ++j) {
            if (i + j < t_size) {
                out += fmt::format("{:02X} ", tp_data[i + j]);
            } else {
                out += "   ";
            }
            if (j == 7)
                out += " ";
        }
        out += " |";
        for (size_t j = 0; j < 16; ++j) {
            if (i + j < t_size) {
                char c = static_cast<char>(tp_data[i + j]);
                out += std::isprint(static_cast<unsigned char>(c)) ? c : '.';
            }
        }
        out += "|\n";
    }
    return out;
}

} // namespace

ScriptHexTable::ScriptHexTable(ScriptDataBlock* tp_db)
    : db_(tp_db) {
    if (db_) {
        db_->addRef();
    }
}

ScriptHexTable::ScriptHexTable(ScriptDataBlock* tp_db, size_t t_offset, size_t t_size)
    : db_(tp_db)
    , sliced_(true)
    , offset_(t_offset)
    , size_(t_size) {
    if (db_) {
        db_->addRef();
    }
}

ScriptHexTable::ScriptHexTable(std::string t_label, size_t t_base_offset, std::vector<uint8_t> t_data)
    : sliced_(t_base_offset > 0)
    , offset_(t_base_offset)
    , size_(t_data.size())
    , label_(std::move(t_label))
    , owned_data_(std::move(t_data)) {
}

ScriptHexTable::~ScriptHexTable() {
    if (db_) {
        db_->release();
    }
}

std::string ScriptHexTable::format() const {
    if (db_) {
        const uint8_t* p_data = db_->getBufferDataPointer();
        const size_t total = db_->getBufferSize();
        const std::string label = fmt::format("DB{}", db_->getDbNumber());
        if (!sliced_) {
            return formatHexDump(label, 0, p_data, total, false);
        }
        if (offset_ >= total || size_ == 0 || p_data == nullptr) {
            return formatHexDump(label, offset_, nullptr, 0, offset_ > 0);
        }
        const size_t avail = std::min(size_, total - offset_);
        return formatHexDump(label, offset_, p_data + offset_, avail, offset_ > 0);
    }
    const uint8_t* p_data = owned_data_.empty() ? nullptr : owned_data_.data();
    return formatHexDump(label_.empty() ? "Area" : label_, offset_, p_data, owned_data_.size(), offset_ > 0);
}

void ScriptHexTable::print() const {
    if (!db_ && label_.empty() && owned_data_.empty()) {
        return;
    }
    fmt::print("{}", format());
}

std::string ScriptHexTable::toString() const {
    if (!db_ && label_.empty() && owned_data_.empty()) {
        return "";
    }
    return format();
}

ScriptHexTable* DataBlockToHexTableCast(ScriptDataBlock* tp_db) {
    if (!tp_db) {
        return nullptr;
    }
    return new ScriptHexTable(tp_db);
}

} // namespace sgrn::s7shell::shell
