#include <sgrn/s7shell/connection/S7Connection.hpp>
#include <sgrn/s7shell/script/ScriptHexTable.hpp>
#include <sgrn/s7shell/script/ScriptS7Area.hpp>
#include <sgrn/s7shell/utils/json-helpers.hpp>
#include <sgrn/scl/utils.hpp>
#include <sgrn/utils/strings.hpp>

#include <fmt/color.h>
#include <fmt/format.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <optional>
#include <snap7.h>
#include <string>
#include <vector>

namespace sgrn::s7shell::shell
{

namespace
{

std::string defaultAreaLabel(int t_area, uint16_t t_db) {
    switch (t_area) {
        case S7AreaPE:
            return "PE (I)";
        case S7AreaPA:
            return "PA (Q)";
        case S7AreaMK:
            return "MK (M)";
        case S7AreaDB:
            return t_db > 0 ? fmt::format("DB{}", t_db) : "DB";
        case S7AreaTM:
            return "TM (T)";
        case S7AreaCT:
            return "CT (C)";
        default:
            return fmt::format("Area(0x{:02X})", t_area);
    }
}

int wordLenByteWidth(int t_word_len) {
    switch (t_word_len) {
        case S7WLBit:
        case S7WLByte:
            return 1;
        case S7WLWord:
        case S7WLTimer:
        case S7WLCounter:
            return 2;
        case S7WLDWord:
        case S7WLReal:
            return 4;
        default:
            return 1;
    }
}

bool parseAreaNameOnly(const std::string& t_raw, int& t_area, uint16_t& t_db, std::string& t_label) {
    std::string tok = sgrn::utils::strings::trim(t_raw);
    if (!tok.empty() && tok[0] == '%') {
        tok = sgrn::utils::strings::trim(tok.substr(1));
    }
    if (tok.empty()) {
        return false;
    }
    const std::string up = sgrn::utils::strings::toUpper(tok);

    if (up == "I" || up == "E" || up == "PE") {
        t_area = S7AreaPE;
        t_db = 0;
        t_label = "PE (I)";
        return true;
    }
    if (up == "Q" || up == "A" || up == "PA") {
        t_area = S7AreaPA;
        t_db = 0;
        t_label = "PA (Q)";
        return true;
    }
    if (up == "M" || up == "MK") {
        t_area = S7AreaMK;
        t_db = 0;
        t_label = "MK (M)";
        return true;
    }
    if (up == "T" || up == "TM") {
        t_area = S7AreaTM;
        t_db = 0;
        t_label = "TM (T)";
        return true;
    }
    if (up == "C" || up == "CT") {
        t_area = S7AreaCT;
        t_db = 0;
        t_label = "CT (C)";
        return true;
    }
    if (up == "DB") {
        t_area = S7AreaDB;
        t_db = 1;
        t_label = "DB1";
        return true;
    }
    if (up.size() > 2 && up.rfind("DB", 0) == 0 && up.find('.') == std::string::npos && up.find(':') == std::string::npos) {
        if (auto n = sgrn::utils::strings::parseInt(up.substr(2)); n.has_value() && *n > 0 && *n <= 65535) {
            t_area = S7AreaDB;
            t_db = static_cast<uint16_t>(*n);
            t_label = fmt::format("DB{}", t_db);
            return true;
        }
    }
    return false;
}

std::string areaPrefixLetter(int t_area) {
    switch (t_area) {
        case S7AreaPE:
            return "I";
        case S7AreaPA:
            return "Q";
        case S7AreaMK:
            return "M";
        case S7AreaTM:
            return "T";
        case S7AreaCT:
            return "C";
        default:
            return "";
    }
}

struct ParsedTarget {
    int area{S7AreaPE};
    uint16_t db{0};
    int start{0};
    int amount{1};
    int word_len{S7WLByte};
    size_t base_offset{0};
    std::string label;
};

std::optional<ParsedTarget> parseAreaAddress(int t_default_area, uint16_t t_default_db, const std::string& t_addr, int t_size_override) {
    std::string tok = sgrn::utils::strings::trim(t_addr);
    if (tok.empty()) {
        return std::nullopt;
    }
    if (tok[0] == '%') {
        tok = sgrn::utils::strings::trim(tok.substr(1));
    }

    if (auto db_raw = ::sgrn::scl::parsePlcDbRawAddr(tok)) {
        ParsedTarget pt;
        pt.area = S7AreaDB;
        pt.db = db_raw->db_number;
        pt.start = db_raw->offset;
        pt.word_len = S7WLByte;
        pt.amount = t_size_override > 0 ? t_size_override : 1;
        pt.base_offset = static_cast<size_t>(std::max(0, pt.start));
        pt.label = fmt::format("DB{}:{}", pt.db, pt.start);
        return pt;
    }

    // Try full PLC address first (e.g. IB0, I0.0, MW10, DB1.DBB4, T0, C0).
    std::optional<::sgrn::scl::PlcAddress> plc = ::sgrn::scl::parsePlcAddress(tok);

    // Support area-relative shorthands: "B0", "W2", "D4", "0.3", or bare "12".
    if (!plc) {
        const std::string pfx = areaPrefixLetter(t_default_area);
        if (!pfx.empty()) {
            const std::string up = sgrn::utils::strings::toUpper(tok);
            if (std::isdigit(static_cast<unsigned char>(up[0]))) {
                if (up.find('.') != std::string::npos) {
                    plc = ::sgrn::scl::parsePlcAddress(pfx + up);
                } else if (auto n = sgrn::utils::strings::parseInt(up); n.has_value() && *n >= 0) {
                    ParsedTarget pt;
                    pt.area = t_default_area;
                    pt.db = t_default_db;
                    pt.start = *n;
                    pt.word_len = S7WLByte;
                    pt.amount = t_size_override > 0 ? t_size_override : 1;
                    pt.base_offset = static_cast<size_t>(*n);
                    pt.label = fmt::format("{}B{}", pfx, *n);
                    return pt;
                }
            } else if ((up[0] == 'B' || up[0] == 'W' || up[0] == 'D') && up.size() >= 2 &&
                       std::isdigit(static_cast<unsigned char>(up[1]))) {
                plc = ::sgrn::scl::parsePlcAddress(pfx + up);
            }
        } else if (t_default_area == S7AreaDB && t_default_db > 0) {
            const std::string up = sgrn::utils::strings::toUpper(tok);
            if (up.rfind("DBX", 0) == 0 || up.rfind("DBB", 0) == 0 || up.rfind("DBW", 0) == 0 || up.rfind("DBD", 0) == 0) {
                plc = ::sgrn::scl::parsePlcAddress(fmt::format("DB{}.{}", t_default_db, up));
            } else if (auto n = sgrn::utils::strings::parseInt(up); n.has_value() && *n >= 0) {
                ParsedTarget pt;
                pt.area = S7AreaDB;
                pt.db = t_default_db;
                pt.start = *n;
                pt.word_len = S7WLByte;
                pt.amount = t_size_override > 0 ? t_size_override : 1;
                pt.base_offset = static_cast<size_t>(*n);
                pt.label = fmt::format("DB{}.DBB{}", t_default_db, *n);
                return pt;
            }
        }
    }

    if (!plc) {
        return std::nullopt;
    }

    ParsedTarget pt;
    pt.area = plc->area;
    pt.db = plc->db_number;
    pt.label = plc->label.empty() ? tok : plc->label;
    if (plc->word_len == S7WLBit && t_size_override <= 0) {
        pt.word_len = S7WLBit;
        pt.start = plc->byte_offset * 8 + plc->bit_index;
        pt.amount = 1;
        pt.base_offset = static_cast<size_t>(std::max(0, plc->byte_offset));
    } else {
        pt.start = plc->byte_offset;
        pt.base_offset = static_cast<size_t>(std::max(0, plc->byte_offset));
        if (t_size_override > 0 && t_size_override != plc->byte_count) {
            pt.word_len = S7WLByte;
            pt.amount = t_size_override;
        } else {
            pt.word_len = plc->word_len;
            pt.amount = t_size_override > 0 ? t_size_override : std::max(1, plc->byte_count);
        }
    }
    return pt;
}

} // namespace

ScriptS7Area::ScriptS7Area(ScriptS7Connection* tp_conn, int t_area, uint16_t t_db)
    : conn_(tp_conn)
    , area_(t_area)
    , db_(t_db)
    , label_(defaultAreaLabel(t_area, t_db)) {
}

ScriptS7Area::ScriptS7Area(ScriptS7Connection* tp_conn, const std::string& t_spec)
    : conn_(tp_conn) {
    if (parseAreaNameOnly(t_spec, area_, db_, label_)) {
        return;
    }
    if (auto pt = parseAreaAddress(S7AreaPE, 0, t_spec, 0)) {
        area_ = pt->area;
        db_ = pt->db;
        start_ = pt->start;
        amount_ = pt->amount;
        word_len_ = pt->word_len;
        base_offset_ = pt->base_offset;
        has_fixed_span_ = true;
        label_ = pt->label;
        return;
    }
    area_ = S7AreaPE;
    label_ = t_spec;
    setError(fmt::format("S7Area: invalid area or address spec '{}'", t_spec));
}

void ScriptS7Area::setError(std::string t_msg) {
    last_op_ok_ = false;
    last_op_err_ = std::move(t_msg);
    fmt::print(stderr, fg(fmt::color::red), "[S7Area] {}\n", last_op_err_);
}

ScriptS7Area* ScriptS7Area::address(const std::string& t_addr, int t_size) {
    auto pt = parseAreaAddress(area_, db_, t_addr, t_size);
    if (!pt) {
        setError(fmt::format("invalid address '{}' for {}", t_addr, label_));
        addRef();
        return this;
    }
    area_ = pt->area;
    db_ = pt->db;
    start_ = pt->start;
    amount_ = pt->amount;
    word_len_ = pt->word_len;
    base_offset_ = pt->base_offset;
    has_fixed_span_ = true;
    label_ = pt->label;
    last_op_ok_ = true;
    last_op_err_.clear();
    addRef();
    return this;
}

ScriptS7Area* ScriptS7Area::get() {
    int start = start_;
    int amount = amount_;
    int word_len = word_len_;
    size_t base = base_offset_;

    if (amount <= 0) {
        if (conn_ && conn_->runtime_) {
            if (area_ == S7AreaDB) {
                if (auto db_res = conn_->schema_.getDb(db_); !db_res.hasError() && db_res.value()) {
                    amount = static_cast<int>(db_res.value()->size_bytes);
                }
            } else {
                amount = static_cast<int>(conn_->runtime_->areaSize(area_));
            }
        }
        start = 0;
        base = 0;
        word_len = S7WLByte;
    }

    if (amount <= 0) {
        setError(fmt::format("no range or address set on {} — call .address(...) or .get(offset, size)", label_));
        addRef();
        return this;
    }

    (void)fetchRange(area_, db_, start, amount, word_len, base);
    addRef();
    return this;
}

ScriptS7Area* ScriptS7Area::get(size_t t_offset, size_t t_size) {
    size_t effective = t_size;
    if (effective == 0 && conn_ && conn_->runtime_) {
        size_t total = 0;
        if (area_ == S7AreaDB) {
            if (auto db_res = conn_->schema_.getDb(db_); !db_res.hasError() && db_res.value()) {
                total = db_res.value()->size_bytes;
            }
        } else {
            total = conn_->runtime_->areaSize(area_);
        }
        if (total > t_offset) {
            effective = total - t_offset;
        }
    }

    if (effective == 0) {
        setError(fmt::format("get({}, 0) on {} requires an explicit size or sized runtime arena", t_offset, label_));
        addRef();
        return this;
    }

    if (t_offset > static_cast<size_t>(std::numeric_limits<int>::max()) ||
        effective > static_cast<size_t>(std::numeric_limits<int>::max())) {
        setError("get(offset, size): offset/size exceeds S7 int range");
        addRef();
        return this;
    }

    start_ = static_cast<int>(t_offset);
    amount_ = static_cast<int>(effective);
    word_len_ = S7WLByte;
    base_offset_ = t_offset;
    has_fixed_span_ = false;

    (void)fetchRange(area_, db_, start_, amount_, word_len_, base_offset_);
    addRef();
    return this;
}

bool ScriptS7Area::fetchRange(int t_area, uint16_t t_db, int t_start, int t_amount, int t_word_len, size_t t_base_offset) {
    if (!conn_) {
        setError("null connection");
        return false;
    }

    base_offset_ = t_base_offset;
    const size_t width = static_cast<size_t>(wordLenByteWidth(t_word_len));
    const size_t total_bytes = (t_word_len == S7WLBit) ? 1 : static_cast<size_t>(t_amount) * width;
    buffer_.assign(total_bytes, 0);

    if (!conn_->client_.isConnected()) {
        if (conn_->wasConnected()) {
            setError("client disconnected");
            return false;
        }
        if (!conn_->runtime_) {
            setError("client not connected and no local PlcRuntime attached");
            return false;
        }
        if (t_area == S7AreaDB) {
            if (!conn_->memory_.readDbMemory(t_db, static_cast<size_t>(t_start), total_bytes, buffer_.data())) {
                setError(fmt::format("offline read failed for DB{} offset={} size={}", t_db, t_start, total_bytes));
                return false;
            }
            last_op_ok_ = true;
            last_op_err_.clear();
            return true;
        }
        if (t_word_len == S7WLBit) {
            const size_t byte_off = static_cast<size_t>(t_start / 8);
            const int bit_idx = t_start % 8;
            uint8_t b = 0;
            if (auto r = conn_->runtime_->readAreaMemory(t_area, byte_off, 1, &b); r.hasError()) {
                setError(r.error());
                return false;
            }
            buffer_[0] = static_cast<uint8_t>((b >> bit_idx) & 0x01);
            last_op_ok_ = true;
            last_op_err_.clear();
            return true;
        }
        const size_t avail = conn_->runtime_->areaSize(t_area);
        if (avail == 0 || static_cast<size_t>(t_start) >= avail) {
            setError(fmt::format("offline area {} has no data at offset {}", label_, t_start));
            return false;
        }
        const size_t to_read = std::min(total_bytes, avail - static_cast<size_t>(t_start));
        if (auto r = conn_->runtime_->readAreaMemory(t_area, static_cast<size_t>(t_start), to_read, buffer_.data()); r.hasError()) {
            setError(r.error());
            return false;
        }
        last_op_ok_ = true;
        last_op_err_.clear();
        return true;
    }

    if (t_word_len == S7WLByte) {
        const int pdu = shell::valueOr(conn_->client_.getNegotiatedPduLength(), 240);
        const size_t chunk_size = std::max(size_t(64), static_cast<size_t>(pdu - 32));
        for (size_t off = 0; off < total_bytes; off += chunk_size) {
            const size_t chunk = std::min(chunk_size, total_bytes - off);
            auto res = conn_->client_.readArea(t_area, t_db, static_cast<int>(t_start + off), static_cast<int>(chunk), S7WLByte);
            if (res.hasError()) {
                setError(std::string(::sgrn::wrappers::s7::toString(res.error())));
                return false;
            }
            std::memcpy(buffer_.data() + off, res.value().data(), std::min(chunk, res.value().size()));
        }
    } else {
        auto res = conn_->client_.readArea(t_area, t_db, t_start, t_amount, t_word_len);
        if (res.hasError()) {
            setError(std::string(::sgrn::wrappers::s7::toString(res.error())));
            return false;
        }
        const size_t copy_len = std::min(buffer_.size(), res.value().size());
        std::memcpy(buffer_.data(), res.value().data(), copy_len);
    }

    last_op_ok_ = true;
    last_op_err_.clear();
    return true;
}

void ScriptS7Area::put(uint64_t t_val) {
    const size_t fixed_bytes =
        (has_fixed_span_ && word_len_ != S7WLBit) ? static_cast<size_t>(amount_) * static_cast<size_t>(wordLenByteWidth(word_len_)) : 0;
    writeScalar(area_, db_, start_, word_len_, fixed_bytes, t_val);
}

void ScriptS7Area::put(size_t t_offset, uint64_t t_val) {
    if (t_offset > static_cast<size_t>(std::numeric_limits<int>::max())) {
        setError("put(offset, value): offset exceeds S7 int range");
        return;
    }
    writeScalar(area_, db_, static_cast<int>(t_offset), S7WLByte, 0, t_val);
}

void ScriptS7Area::putBytes(const CScriptArray& t_bytes) {
    auto bytes = extractByteArray(t_bytes);
    if (bytes.hasError()) {
        setError(bytes.error());
        return;
    }
    if (has_fixed_span_ && word_len_ == S7WLBit && bytes.value().size() != 1) {
        setError("1-bit target expects a single byte (0 or 1)");
        return;
    }
    if (has_fixed_span_ && word_len_ != S7WLBit) {
        const size_t fixed_bytes = static_cast<size_t>(amount_) * static_cast<size_t>(wordLenByteWidth(word_len_));
        if (bytes.value().size() > fixed_bytes) {
            setError(fmt::format("byte array length {} overflows {}-byte target {}", bytes.value().size(), fixed_bytes, label_));
            return;
        }
    }
    writeRawBytes(area_, db_, start_, word_len_, bytes.value());
}

void ScriptS7Area::putBytesAt(size_t t_offset, const CScriptArray& t_bytes) {
    if (t_offset > static_cast<size_t>(std::numeric_limits<int>::max())) {
        setError("put(offset, bytes): offset exceeds S7 int range");
        return;
    }
    auto bytes = extractByteArray(t_bytes);
    if (bytes.hasError()) {
        setError(bytes.error());
        return;
    }
    writeRawBytes(area_, db_, static_cast<int>(t_offset), S7WLByte, bytes.value());
}

void ScriptS7Area::writeScalar(int t_area, uint16_t t_db, int t_start, int t_word_len, size_t t_fixed_width, uint64_t t_val) {
    if (t_word_len == S7WLBit) {
        if (t_val > 1) {
            setError(fmt::format("value 0x{:X} ({}) overflows 1-bit target {} (must be 0 or 1)", t_val, t_val, label_));
            return;
        }
        writeRawBytes(t_area, t_db, t_start, S7WLBit, {static_cast<uint8_t>(t_val)});
        return;
    }

    auto encoded = encodeScalarBigEndian(t_val, t_fixed_width);
    if (encoded.hasError()) {
        setError(fmt::format("{} ({})", encoded.error(), label_));
        return;
    }
    writeRawBytes(t_area, t_db, t_start, S7WLByte, encoded.value());
}

void ScriptS7Area::writeRawBytes(int t_area, uint16_t t_db, int t_start, int t_word_len, const std::vector<uint8_t>& t_bytes) {
    if (!conn_) {
        setError("null connection");
        return;
    }
    if (t_bytes.empty()) {
        return;
    }
    if (t_start < 0 || static_cast<size_t>(t_start) > std::numeric_limits<size_t>::max() - t_bytes.size()) {
        setError("write range overflow");
        return;
    }

    if (!conn_->client_.isConnected()) {
        if (conn_->wasConnected()) {
            setError("client disconnected");
            return;
        }
        if (!conn_->runtime_) {
            setError("client not connected and no local PlcRuntime attached");
            return;
        }
        if (t_area == S7AreaDB) {
            if (auto r = conn_->memory_.writeDbMemory(t_db, static_cast<size_t>(t_start), t_bytes.size(), t_bytes.data()); r.hasError()) {
                setError(std::string(::sgrn::gateway::twin::toString(r.error())));
                return;
            }
            conn_->runtime_->markDirty(t_db, static_cast<uint32_t>(t_start), static_cast<uint32_t>(t_bytes.size()));
        } else if (t_word_len == S7WLBit) {
            if (t_bytes[0] > 1) {
                setError("bit value must be 0 or 1");
                return;
            }
            if (auto r = conn_->runtime_->writeAreaBit(t_area, static_cast<size_t>(t_start / 8), t_start % 8, t_bytes[0] != 0);
                r.hasError()) {
                setError(r.error());
                return;
            }
        } else {
            if (auto r = conn_->runtime_->writeAreaMemory(t_area, static_cast<size_t>(t_start), t_bytes.size(), t_bytes.data(), true);
                r.hasError()) {
                setError(r.error());
                return;
            }
        }
        last_op_ok_ = true;
        last_op_err_.clear();
        return;
    }

    const int amount = (t_word_len == S7WLBit) ? 1 : static_cast<int>(t_bytes.size());
    const int wl = (t_word_len == S7WLBit) ? S7WLBit : S7WLByte;
    if (auto r = conn_->client_.writeArea(t_area, t_db, t_start, amount, wl, t_bytes.data()); r.hasError()) {
        setError(std::string(::sgrn::wrappers::s7::toString(r.error())));
        return;
    }
    last_op_ok_ = true;
    last_op_err_.clear();
}

ScriptHexTable* ScriptS7Area::dump() const {
    return new ScriptHexTable(label_, base_offset_, buffer_);
}

ScriptHexTable* ScriptS7Area::dump(size_t t_offset, size_t t_size) const {
    if (buffer_.empty()) {
        return new ScriptHexTable(label_, t_offset, {});
    }

    size_t rel = 0;
    size_t display_off = t_offset;
    if (t_offset >= base_offset_) {
        rel = t_offset - base_offset_;
    } else if (t_offset < buffer_.size()) {
        rel = t_offset;
        display_off = base_offset_ + t_offset;
    } else {
        return new ScriptHexTable(label_, t_offset, {});
    }

    if (rel >= buffer_.size()) {
        return new ScriptHexTable(label_, display_off, {});
    }
    const size_t avail = buffer_.size() - rel;
    const size_t span = (t_size == 0) ? avail : std::min(t_size, avail);
    std::vector<uint8_t> slice(buffer_.begin() + static_cast<ptrdiff_t>(rel), buffer_.begin() + static_cast<ptrdiff_t>(rel + span));
    return new ScriptHexTable(label_, display_off, std::move(slice));
}

std::string ScriptS7Area::hex() const {
    return shell::bytesToHex(buffer_);
}

std::string ScriptS7Area::toString() const {
    return hex();
}

} // namespace sgrn::s7shell::shell
