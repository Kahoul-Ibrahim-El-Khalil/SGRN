#pragma once

#include <sgrn/s7shell/script/AngelScriptObject.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sgrn::s7shell::shell
{

class ScriptDataBlock;

class ScriptHexTable : public AngelScriptObject {
public:
    explicit ScriptHexTable(ScriptDataBlock* tp_db);
    ScriptHexTable(ScriptDataBlock* tp_db, size_t t_offset, size_t t_size);
    ScriptHexTable(std::string t_label, size_t t_base_offset, std::vector<uint8_t> t_data);
    ~ScriptHexTable() override;

    void print() const;
    std::string toString() const;

private:
    std::string format() const;

    ScriptDataBlock* db_{nullptr};
    bool sliced_{false};
    size_t offset_{0};
    size_t size_{0};
    std::string label_;
    std::vector<uint8_t> owned_data_;
};

ScriptHexTable* DataBlockToHexTableCast(ScriptDataBlock* tp_db);

} // namespace sgrn::s7shell::shell
