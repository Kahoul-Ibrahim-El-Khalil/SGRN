#pragma once

#include <sgrn/s7shell/script/AngelScriptObject.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class CScriptArray;

namespace sgrn::s7shell::shell
{

struct ScriptS7Connection;
class ScriptHexTable;

/**
 * @brief Fluent low-level S7 memory area & address view for AngelScript.
 *
 * Separates transport/runtime I/O (get/put) from hex formatting (dump):
 *   plc.area("I").address("IB0", 12).get().dump()
 *   plc.area(Area_PE).get(0, 12).dump()
 *   plc.area("I").put(0, 0xABC12)
 */
class ScriptS7Area : public AngelScriptObject {
public:
    ScriptS7Area(ScriptS7Connection* tp_conn, int t_area, uint16_t t_db = 0);
    ScriptS7Area(ScriptS7Connection* tp_conn, const std::string& t_spec);

    ScriptS7Area* address(const std::string& t_addr, int t_size = 0);
    ScriptS7Area* get();
    ScriptS7Area* get(size_t t_offset, size_t t_size = 0);

    void put(uint64_t t_val);
    void put(size_t t_offset, uint64_t t_val);
    void putBytes(const CScriptArray& t_bytes);
    void putBytesAt(size_t t_offset, const CScriptArray& t_bytes);

    ScriptHexTable* dump() const;
    ScriptHexTable* dump(size_t t_offset, size_t t_size = 0) const;

    std::string hex() const;
    std::string toString() const;

    bool lastOpOk() const {
        return last_op_ok_;
    }
    std::string lastOpError() const {
        return last_op_err_;
    }

private:
    bool fetchRange(int t_area, uint16_t t_db, int t_start, int t_amount, int t_word_len, size_t t_base_offset);
    void writeScalar(int t_area, uint16_t t_db, int t_start, int t_word_len, size_t t_fixed_width, uint64_t t_val);
    void writeRawBytes(int t_area, uint16_t t_db, int t_start, int t_word_len, const std::vector<uint8_t>& t_bytes);
    void setError(std::string t_msg);

    ScriptS7Connection* conn_{nullptr};
    int area_{0};
    uint16_t db_{0};
    int start_{0};
    int amount_{0};
    int word_len_{2}; // S7WLByte
    size_t base_offset_{0};
    bool has_fixed_span_{false};
    std::string label_;
    std::vector<uint8_t> buffer_;
    bool last_op_ok_{true};
    std::string last_op_err_;
};

} // namespace sgrn::s7shell::shell
