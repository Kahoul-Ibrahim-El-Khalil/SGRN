// =============================================================================
// AsApiEmitter.cpp — Generates declaration-only AngelScript .as files
// =============================================================================

#include <sgrn/scl/AsApiEmitter.hpp>
#include <sgrn/utils/strings.hpp>

#include <fmt/format.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace sgrn::scl
{

namespace fs = std::filesystem;

static const char* SHELL_API_TEMPLATE = R"(// s7shell_api.as — Built-in S7Shell API declarations for IDE / linting.
// Tooling-only: DO NOT load into AngelScript engine at runtime.

// Siemens-native type aliases
typedef bool BOOL;
typedef int8 SINT;
typedef uint8 USINT;
typedef uint8 BYTE;
typedef int16 INT;
typedef uint16 UINT;
typedef uint16 WORD;
typedef int DINT;
typedef uint UDINT;
typedef uint DWORD;
typedef int64 LINT;
typedef uint64 ULINT;
typedef uint64 LWORD;
typedef float REAL;
typedef double LREAL;
typedef int TIME;
typedef int64 LTIME;
typedef uint16 DATE;
typedef uint TOD;
typedef uint64 LTOD;

class DTL {
    DTL();
    DTL& opAssign(const DTL &in);
    string toString() const;
}

class HexTable {
    void print() const;
    string toString() const;
}

class S7Area {
    S7Area@ address(const string &in addr, int size = 0);
    S7Area@ get();
    S7Area@ get(uint offset, uint size = 0);
    void put(uint64 val);
    void put(uint offset, uint64 val);
    void put(const array<uint8> &in bytes);
    void put(uint offset, const array<uint8> &in bytes);
    HexTable@ dump() const;
    HexTable@ dump(uint offset, uint size = 0) const;
    string hex() const;
    string toString() const;
    bool lastOpOk() const;
    string lastOpError() const;
}

class S7PathBatch {
    string read() const;
    void put();
    void get();
    string toJson() const;
}

class FieldProxy {
    FieldProxy& opAssign(float);
    FieldProxy& opAssign(double);
    FieldProxy& opAssign(int);
    FieldProxy& opAssign(uint);
    FieldProxy& opAssign(int8);
    FieldProxy& opAssign(uint8);
    FieldProxy& opAssign(int16);
    FieldProxy& opAssign(uint16);
    FieldProxy& opAssign(int64);
    FieldProxy& opAssign(uint64);
    FieldProxy& opAssign(bool);
    FieldProxy& opAssign(const string &in);
    FieldProxy& opAssign(DTL@);
    FieldProxy& opAssign(array<int>@);
    FieldProxy& opAssign(array<uint>@);
    FieldProxy& opAssign(array<int64>@);
    FieldProxy& opAssign(array<uint64>@);
    FieldProxy& opAssign(array<float>@);
    FieldProxy& opAssign(array<double>@);
    FieldProxy& opAssign(array<bool>@);
    FieldProxy& opAssign(array<string>@);
    FieldProxy& opAssign(dictionary@);
    FieldProxy& opAssign(array<dictionary@>@);
    void print() const;
    FieldProxy@ opIndex(const string &in);
    FieldProxy@ opIndex(int);
    string get();
    void put();
    void put(const string &in);
    void put(double);
    void put(int);
    void put(bool);
    void put(DTL@);
    bool lastOpOk() const;
    string lastOpError() const;
}

class DataBlock {
    HexTable@ hex();
    string get(const string &in);
    double getReal(const string &in);
    int getInt(const string &in);
    bool getBool(const string &in);
    void put();
    void put(const string &in, const string &in);
    void put(const string &in, double);
    void put(const string &in, int);
    void put(const string &in, bool);
    void put(const string &in, DTL@);
    void put(uint offset, uint64 val);
    void put(uint offset, const array<uint8> &in bytes);
    DataBlock@ get();
    DataBlock@ get(uint bytes);
    DataBlock@ get(uint offset, uint size);
    HexTable@ dump() const;
    HexTable@ dump(uint offset, uint size = 0) const;
    bool lastOpOk() const;
    string lastOpError() const;
    DTL@ lastRequestTime() const;
    DTL@ lastResponseTime() const;
    string getRetry(const string &in, int maxRetries = 3);
    bool putRetry(const string &in, const string &in, int maxRetries = 3);
    bool putRetry(const string &in, double, int maxRetries = 3);
    bool putRetry(const string &in, int, int maxRetries = 3);
    bool putRetry(const string &in, bool, int maxRetries = 3);
    uint16 number() const;
    string name() const;
    string toJson() const;
    string diff() const;
    void print() const;
    FieldProxy@ opIndex(const string &in);
    S7PathBatch@ path(const string &in);
    void registerSize(uint bytes);
    void addField(const string &in name, const string &in type, uint offset, uint16 count = 1);
}

class TagTable {
    string get(const string &in);
    double getReal(const string &in);
    int getInt(const string &in);
    bool getBool(const string &in);
    void put();
    void put(const string &in, const string &in);
    void put(const string &in, double);
    void put(const string &in, int);
    void put(const string &in, bool);
    void get();
    S7PathBatch@ path(const string &in);
    bool lastOpOk() const;
    string lastOpError() const;
    DTL@ lastRequestTime() const;
    DTL@ lastResponseTime() const;
    string getRetry(const string &in, int maxRetries = 3);
    bool putRetry(const string &in, const string &in, int maxRetries = 3);
    bool putRetry(const string &in, double, int maxRetries = 3);
    bool putRetry(const string &in, int, int maxRetries = 3);
    bool putRetry(const string &in, bool, int maxRetries = 3);
}

class S7SchemaStore {
    void print();
}

class S7Diagnostics {
    string connectionInfo() const;
    int lastError() const;
    string lastErrorText() const;
    string pduInfo() const;
    string status() const;
    bool isRunning() const;
    string cpuInfo() const;
    string orderCode() const;
    string cpInfo() const;
    string info() const;
    string diagnosticBuffer(int count = 10) const;
    string szl(int id, int index) const;
    string szlList() const;
    string listBlocks() const;
    string listBlocksOfType(int block_type) const;
    string blockInfo(int block_type, uint16 block_number) const;
    string protection() const;
}

class S7PlcControl {
    void hotStart();
    void coldStart();
    void stop();
    string clock() const;
    void setClock(int year, int month, int day, int hour, int minute, int second);
    void syncClockToSystem();
    void setPassword(const string &in password);
    void clearPassword();
    void copyRamToRom(int timeout_ms);
    void compress(int timeout_ms);
}

class S7Memory {
    string readArea(int area, uint16 db, int start, int size, int word_len = 2);
    void writeArea(int area, uint16 db, int start, const string &in hex, int word_len = 2);
    string readAddress(const string &in address, int size = 0);
    void writeAddress(const string &in address, const string &in hex);
    string readTag(const string &in name);
    void writeTag(const string &in name, const string &in hex);
    string tagInfo(const string &in name) const;
    string decodeTag(const string &in name, const string &in hex) const;
    string listTags() const;
    string readDB(uint16 db, int start, int size);
    void writeDB(uint16 db, int start, const string &in hex);
    string readMB(int start, int size);
    void writeMB(int start, const string &in hex);
    string readEB(int start, int size);
    void writeEB(int start, const string &in hex);
    string readAB(int start, int size);
    void writeAB(int start, const string &in hex);
    string readTM(int start, int count);
    void writeTM(int start, int count, const string &in hex);
    string readCT(int start, int count);
    void writeCT(int start, int count, const string &in hex);
    bool saveHexToFile(const string &in path, const string &in hex) const;
    string loadHexFromFile(const string &in path) const;
}

class S7Blocks {
    string upload(int block_type, uint16 num, int max_size = 65536);
    string fullUpload(int block_type, uint16 num, int max_size = 65536);
    void download(uint16 num, const string &in hex);
    void deleteBlock(int block_type, uint16 num);
    string dbGet(uint16 db, int max_size = 65536);
    void dbFill(uint16 db, int fill_char);
    string pgBlockInfo(const string &in hex) const;
    bool uploadToFile(int block_type, uint16 num, const string &in path, bool full = true);
    bool downloadFromFile(uint16 num, const string &in path);
    bool dbGetToFile(uint16 db, const string &in path);
}

class S7Connection {
    bool connectWithTsap(const string &in ip, uint16 local, uint16 remote);
    void useTsap(uint16 local, uint16 remote);
    void useRackSlot();
    bool usesTsap() const;
    uint16 localTsap() const;
    uint16 remoteTsap() const;
    int getParamInt(int param) const;
    void setParamInt(int param, int value);
    uint16 getParamUInt16(int param) const;
    void setParamUInt16(int param, uint16 value);
    string paramSummary() const;
}

class S7Async {
    void reset();
    bool beginReadArea(int area, uint16 db, int start, int size, int word_len = 2);
    bool beginReadDB(uint16 db, int start, int size);
    bool beginFullUpload(int block_type, uint16 num, int max_size = 65536);
    bool beginDownload(uint16 num, const string &in hex);
    bool isDone();
    bool wait(int timeout_ms = 5000);
    int lastOpError() const;
    string resultHex() const;
}

class PlcRuntime {
    PlcRuntime();
    PlcRuntime(const string &in schemaPath);
    void loadSclSchema(const string &in path);
    void loadJsonSchema(const string &in path);
    void registerDb(uint16 num, uint size, const string &in name = "");
    void registerUdt(const string &in name, uint size);
    void addUdtField(const string &in udtName, const string &in name, const string &in typeStr, uint offset, uint16 count = 1);
    void loadRegistry(const string &in path);
    bool hasDirty(uint16 db) const;
    void sync();
    void syncDb(uint16 db);
    string dirtySnapshot() const;
    bool defineTag(const string &in name, const string &in type, const string &in addr);
    bool hasDirtyTags() const;
    string tagList() const;
    string tagList(const string &in table) const;
    string tagTables() const;
    string tagInfo(const string &in name) const;
    DataBlock@ db(uint16 db);
    S7Area@ area(int area, uint16 db = 0);
    S7Area@ area(const string &in spec);
    S7Area@ address(const string &in addr, int size = 0);
    bool set(uint16 db, const string &in path, const string &in value);
    string get(uint16 db, const string &in path) const;
    string getJson(uint16 db) const;
    bool setReal(const string &in dotted, double val);
    bool setBool(const string &in dotted, bool val);
    bool setInt(const string &in dotted, int64 val);
    string getReal(const string &in dotted) const;
    bool setBit(uint16 db, uint byteOffset, int bitIndex, bool value);
    void DBS();
    void UDTS();
}

class S7Client {
    S7Client(const string &in ip, int rack, int slot, uint16 port = 102);
    S7Client(const string &in ip, int rack, int slot, uint16 port, const string &in schemaPath);
    S7Client(const string &in ip, int rack, int slot, uint16 port, PlcRuntime@ rt);
    PlcRuntime@ runtime() const;
    DataBlock@ db(uint16 db);
    S7Area@ area(int area, uint16 db = 0);
    S7Area@ area(const string &in spec);
    S7Area@ address(const string &in addr, int size = 0);
    DataBlock@ db(const string &in name);
    TagTable@ tags();
    string tagGet(const string &in name);
    double tagGetReal(const string &in name);
    int tagGetInt(const string &in name);
    bool tagGetBool(const string &in name);
    void tagPut(const string &in name, const string &in value);
    void tagPut(const string &in name, double value);
    void tagPut(const string &in name, int value);
    void tagPut(const string &in name, bool value);
    void disconnect();
    bool isConnected() const;
    void loadSclSchema(const string &in path);
    void loadJsonSchema(const string &in path);
    void registerDb(uint16 num, uint size, const string &in name = "");
    void registerUdt(const string &in name, uint size);
    void addUdtField(const string &in udtName, const string &in name, const string &in typeStr, uint offset, uint16 count = 1);
    void loadRegistry(const string &in path);
    bool hasSchema() const;
    bool hasRegistry() const;
    S7Diagnostics@ diagnostics();
    S7PlcControl@ control();
    S7Memory@ memory();
    S7Blocks@ blocks();
    S7Async@ asyncIo();
    void reconnect();
    bool reconnectOk();
    bool reconnectWithRetry(int maxAttempts = 3, int delayMs = 500);
    bool ping();
    string lastError() const;
    int lastErrorCode() const;
    int execTime() const;
    bool lastOpOk() const;
    void clearLastError();
    void setConnectionType(int type);
    void setPort(uint16 port);
    int connectionType() const;
    uint16 port() const;
    S7Connection@ connection();
    S7SchemaStore@ schema();
    string read(const string &in address);
    void write(const string &in address, const string &in val);
    string listSymbols(const string &in filter);
    string searchSymbols(const string &in query);
}

class S7Server {
    S7Server(PlcRuntime@ rt, const string &in bindIp, uint16 port = 102);
    bool start();
    void stop();
    bool isRunning() const;
    int clientsCount() const;
    int getCpuStatus() const;
}

class OpcUaServer {
    OpcUaServer(PlcRuntime@ rt, uint16 port = 4840);
    bool start();
    void stop();
    bool isRunning() const;
    int clientsCount() const;
    uint16 getPort() const;
}

class Gateway {
    Gateway(PlcRuntime@ rt);
    void start(const string &in ip, uint16 port = 8080);
    void stop();
    bool isRunning() const;
    void broadcast(const string &in json);
    void broadcast();
    void setAutoBroadcast(bool enable);
    bool autoBroadcast() const;
    void loadPolicy(const string &in path);
    void setTls(const string &in certPath, const string &in keyPath);
    void clearTls();
    bool isTlsEnabled() const;
}

class HttpServer {
    HttpServer(PlcRuntime@ rt);
    void start(const string &in ip, uint16 port = 8080);
    void stop();
    bool isRunning() const;
    void loadPolicy(const string &in path);
    void setTls(const string &in certPath, const string &in keyPath);
    void clearTls();
    bool isTlsEnabled() const;
}

class WebSocketServer {
    WebSocketServer(PlcRuntime@ rt);
    void start(const string &in ip, uint16 port = 9001);
    void stop();
    bool isRunning() const;
    void broadcast(const string &in json);
    void broadcast();
    void setAutoBroadcast(bool enable);
    bool autoBroadcast() const;
    void loadPolicy(const string &in path);
    void setTls(const string &in certPath, const string &in keyPath);
    void clearTls();
    bool isTlsEnabled() const;
}

class HttpResponse {
    int status() const;
    bool ok() const;
    string body() const;
    string error() const;
    bool hasHeader(const string &in name) const;
    string header(const string &in name) const;
}

class HttpClient {
    HttpClient(const string &in baseUrl);
    string baseUrl() const;
    string lastError() const;
    void setHeader(const string &in name, const string &in value);
    void removeHeader(const string &in name);
    void clearHeaders();
    void setBearer(const string &in token);
    void setTimeout(uint timeoutMs);
    void setVerifyTls(bool verify);
    void setCaCert(const string &in caPath);
    void setFollowRedirects(bool follow);
    HttpResponse@ get(const string &in path);
    HttpResponse@ post(const string &in path, const string &in body, const string &in contentType = "application/json");
    HttpResponse@ put(const string &in path, const string &in body, const string &in contentType = "application/json");
    HttpResponse@ patch(const string &in path, const string &in body, const string &in contentType = "application/json");
    HttpResponse@ del(const string &in path, const string &in body = "", const string &in contentType = "application/json");
}

class DatastoreClient {
    DatastoreClient(const string &in url, const string &in publicToken, const string &in privateToken);
    DatastoreClient(const string &in url, const string &in sessionToken);
    string url() const;
    string lastError() const;
    void setUserAuth(const string &in email, const string &in password);
    void setVerifyTls(bool verify);
    void setCaCert(const string &in caPath);
    void setTimeout(uint timeoutMs);
    bool connect();
    bool isConnected() const;
    void disconnect();
    bool upload(const string &in remotePath, const string &in localPath);
    bool uploadText(const string &in remotePath, const string &in content);
    bool download(const string &in remotePath, const string &in localPath);
    bool mkdir(const string &in remotePath);
    string list(const string &in path = "/");
    int syncDir(const string &in localDir, const string &in remotePrefix = "/telemetry");
}

funcdef void TimerCallback();

class Timer {
    Timer(TimerCallback@ cb, uint intervalMs, bool repeat = true);
    void start();
    void stop();
    bool isRunning() const;
    bool isRepeating() const;
    uint intervalMs() const;
    uint64 count() const;
}

class Persistence {
    Persistence(PlcRuntime@ rt);
    Persistence(PlcRuntime@ rt, const string &in outDir);
    void configure(const string &in outDir);
    void configure(const string &in outDir, const string &in format, const string &in mode);
    void start();
    void flush();
    void stop();
    bool isActive() const;
    string outDir() const;
}

class SimParams {
    uint64 seed;
    uint timestep_ms;
    uint duration_s;
    double noise_level;
    string fault;
}

funcdef void SimTickFn(PlcRuntime@, double, uint64);

class SimEngine {
    SimEngine(PlcRuntime@ rt, SimParams@ params);
    void onTick(SimTickFn@ fn);
    void run();
    double nextNormal();
}

class WalReplayer {
    WalReplayer(const string &in archivePath);
    WalReplayer(const string &in archivePath, PlcRuntime@ rt);
    void speed(double factor);
    double speed() const;
    bool run();
}

class S7ProxySession {
    S7ProxySession(S7Client@ src, S7Client@ dst);
    void addMapping(uint16 srcDb, uint16 dstDb, int intervalMs, uint size = 0);
    void start();
    void stop();
    bool running() const;
}

class GatewayClient {
    GatewayClient(PlcRuntime@ rt);
    void subscribeDb(uint16 db);
    void unsubscribeDb(uint16 db);
    void publishOnDirty(bool enable);
    void useBinary(bool enable);
    bool connect(const string &in url);
    void sync();
    void disconnect();
    bool connected() const;
    string lastError() const;
}

class GatewaySync {
    GatewaySync(PlcRuntime@ rt);
    void subscribeDb(uint16 db);
    void unsubscribeDb(uint16 db);
    void publishOnDirty(bool enable);
    void useBinary(bool enable);
    bool connect(const string &in url);
    void sync();
    void disconnect();
    bool connected() const;
    string lastError() const;
}

class GatewayServer {
    GatewayServer(PlcRuntime@ rt);
    bool start(uint16 port = 8000);
    void stop();
    bool isRunning() const;
    void broadcast();
    string lastError() const;
}

// Constants
const int Area_DB;
const int Area_MK;
const int Area_PE;
const int Area_PA;
const int Area_I;
const int Area_Q;
const int Area_M;
const int Area_TM;
const int Area_CT;
const int WL_Bit;
const int WL_Byte;
const int WL_Word;
const int WL_DWord;
const int Block_OB;
const int Block_DB;
const int Block_SDB;
const int Block_FC;
const int Block_SFC;
const int Block_FB;
const int Block_SFB;
const int ConnType_PG;
const int ConnType_OP;
const int ConnType_BASIC;
const int Param_RemotePort;
const int Param_PingTimeout;
const int Param_SendTimeout;
const int Param_RecvTimeout;
const int Param_WorkInterval;
const int Param_SrcTSap;
const int Param_PDURequest;
const int Param_BSendTimeout;
const int Param_BRecvTimeout;

// Core, shell & utility globals
void print(const string &in str);
void print(float v);
void print(double v);
void print(int v);
void print(uint v);
void print(bool v);
void print(int64 v);
void print(uint64 v);
string prettyJson(const string &in json);
void sleep(int ms);
int rand();
void clear();
void timing(bool enable);
void help();
string getEnv(const string &in name);

// Time & PLC clock globals
string get_dtl_now();
DTL@ dtl();
DTL@ dtl(const string &in iso);
int64 now_ms();
int now_time();
uint now_tod();
string formatTime(int ms);
string formatDate(uint16 days);
string formatTOD(uint ms);
int dtlToTimeMs(DTL@ ts);
uint dtlToTodMs(DTL@ ts);
void setPlcTime(int year, int month, int day, int hour, int minute, int second);
void advancePlcTime(int delta_ms);
void resetPlcTime();

// Math globals
double sin(double);  float sin(float);
double cos(double);  float cos(float);
double tan(double);  float tan(float);
double asin(double); float asin(float);
double acos(double); float acos(float);
double atan(double); float atan(float);
double atan2(double, double); float atan2(float, float);
double sqrt(double); float sqrt(float);
double pow(double, double); float pow(float, float);
double exp(double);  float exp(float);
double log(double);  float log(float);
double log10(double); float log10(float);
double floor(double); float floor(float);
double ceil(double); float ceil(float);
double abs(double);  float abs(float);  int abs(int);

// Filesystem globals
bool writeFile(const string &in path, const string &in content);
bool appendFile(const string &in path, const string &in content);
bool exists(const string &in path);
bool isfile(const string &in path);
bool isdir(const string &in path);
bool mkdir(const string &in path);
bool remove(const string &in path);
bool remove_all(const string &in path);
string absStr(const string &in path);
void abs(const string &in path);
string pwdStr();
void pwd();
bool cd(const string &in path);
string lsStr(const string &in path = "");
void ls(const string &in path = "");
string readFileStr(const string &in path);
void readFile(const string &in path);

// Async Timer & Harness globals
Timer@ setInterval(TimerCallback@ cb, uint intervalMs);
Timer@ setTimeout(TimerCallback@ cb, uint delayMs);
void clearTimer(Timer@ timer);
void stopAllTimers();

funcdef bool CondFn();
funcdef void TestFn();
void fail(const string &in msg = "Assertion failed");
void assert(bool cond, const string &in msg = "Assertion failed");
void assertTrue(bool cond, const string &in msg = "Expected true");
void assertFalse(bool cond, const string &in msg = "Expected false");
void assertEq(int64 actual, int64 expected, const string &in msg = "");
void assertEq(uint64 actual, uint64 expected, const string &in msg = "");
void assertEq(const string &in actual, const string &in expected, const string &in msg = "");
void assertEq(bool actual, bool expected, const string &in msg = "");
void assertNear(double actual, double expected, double eps = 0.0001, const string &in msg = "");
void exit(int code = 0);
bool waitUntil(CondFn@ cond, uint timeoutMs = 5000, uint pollMs = 20);
void waitForShutdown();
bool runTest(const string &in name, TestFn@ fn);
array<string>@ args();
uint argCount();
string arg(uint index);
)";

std::string_view AsApiEmitter::shellApiDeclarations() noexcept {
    return SHELL_API_TEMPLATE;
}

static bool isStringType(DataType t) {
    return t == DataType::String || t == DataType::WString || t == DataType::XString || t == DataType::XWString;
}

static const char* scalarAsType(DataType type) {
    switch (type) {
        case DataType::Bool:
            return "bool";
        case DataType::Byte:
        case DataType::USInt:
            return "uint8";
        case DataType::SInt:
            return "int8";
        case DataType::Word:
        case DataType::UInt:
        case DataType::Date:
        case DataType::Counter:
        case DataType::Timer:
            return "uint16";
        case DataType::Int:
            return "int16";
        case DataType::DWord:
        case DataType::UDInt:
            return "uint";
        case DataType::DInt:
            return "int";
        case DataType::LWord:
        case DataType::ULInt:
            return "uint64";
        case DataType::LInt:
            return "int64";
        case DataType::Real:
            return "float";
        case DataType::LReal:
            return "double";
        case DataType::Char:
        case DataType::WChar:
        case DataType::String:
        case DataType::WString:
        case DataType::XString:
        case DataType::XWString:
            return "string";
        case DataType::Time:
            return "int";
        case DataType::LTime:
            return "int64";
        case DataType::TimeOfDay:
            return "uint";
        case DataType::LTimeOfDay:
            return "uint64";
        default:
            return "";
    }
}

static void emitMembers(std::ostringstream& t_out, const std::vector<DbField>& t_fields, const std::string& t_parent,
    const std::string& t_indent, std::ostringstream& t_nested) {
    for (const auto& f : t_fields) {
        const std::string name = sgrn::utils::strings::sanitizeIdentifier(f.name);
        const bool is_string = isStringType(f.type);
        if (f.count > 1 && !is_string) {
            if (!f.udt_name.empty()) {
                t_out << t_indent << "array<" << sgrn::utils::strings::sanitizeIdentifier(f.udt_name) << "@> " << name << ";\n";
            } else if (const char* elem = scalarAsType(f.type)) {
                t_out << t_indent << "array<" << elem << "> " << name << ";\n";
            } else {
                t_out << t_indent << "// NOTE: " << name << " omitted (runtime skips it too)\n";
            }
            continue;
        }
        if (!f.udt_name.empty() && f.type == DataType::Struct) {
            t_out << t_indent << sgrn::utils::strings::sanitizeIdentifier(f.udt_name) << "@ " << name << ";\n";
            continue;
        }
        if (!f.children.empty()) {
            const std::string nested = t_parent + "_" + name;
            std::ostringstream nested_body;
            emitMembers(nested_body, f.children, nested, "    ", t_nested);
            t_nested << "class " << nested << "\n{\n" << nested_body.str() << "}\n\n";
            t_out << t_indent << nested << "@ " << name << ";\n";
            continue;
        }
        if (!f.udt_name.empty()) {
            if (const char* prim = scalarAsType(f.type)) {
                t_out << t_indent << prim << " " << name << ";\n";
                continue;
            }
        }
        if (f.type == DataType::DTL || f.type == DataType::DateTime) {
            t_out << t_indent << "DTL@ " << name << ";\n";
            continue;
        }
        if (const char* prim = scalarAsType(f.type)) {
            t_out << t_indent << prim << " " << name << ";\n";
        } else {
            t_out << t_indent << "// NOTE: " << name << " omitted (runtime skips it too)\n";
        }
    }
}

static void emitClass(std::ostringstream& t_out, const std::string& t_name, const std::vector<DbField>& t_fields, bool t_db_methods) {
    std::ostringstream nested;
    std::ostringstream body;
    emitMembers(body, t_fields, t_name, "    ", nested);
    t_out << nested.str();
    t_out << "class " << t_name << "\n{\n" << body.str();
    if (t_db_methods) {
        t_out << "    void put();\n";
        t_out << "    " << t_name << "@ get();\n";
        t_out << "    void print() const;\n";
        t_out << "    string toJson() const;\n";
    }
    t_out << "}\n";
}

Result<void, std::string> AsApiEmitter::emit(const PlcSchemaStore& store, const AsEmitterOptions& opts) {
    // include_predefined and include_shell_api both wire the native API
    // surface into the output directory; emitting both would double-declare
    // it (PlcRuntime, Persistence, print, ...) and confuse IDE tooling.
    if (opts.include_predefined && opts.include_shell_api) {
        return Error(
            "--include-predefined and --include-shell-api are mutually exclusive: both declare the native API surface; pass only one.");
    }

    std::error_code ec;
    fs::create_directories(opts.output_dir, ec);
    if (ec) {
        return Error("Failed to create output directory: " + ec.message());
    }

    // Native s7shell API surface (PlcRuntime, S7Client, Persistence, ...).
    std::ostringstream api_out;
    api_out << SHELL_API_TEMPLATE << "\n";

    // Schema UDT declarations (non-scalar-alias types only; scalar aliases
    // resolve to primitives and need no class declarations).
    std::ostringstream udts_out;
    for (const auto& udt : store.udts()) {
        if (udt.is_scalar_alias)
            continue;
        emitClass(udts_out, sgrn::utils::strings::sanitizeIdentifier(udt.name), udt.fields, false);
        udts_out << "\n";
    }

    // DB classes + globals, mirroring exactly what the s7shell runtime
    // registers (SchemaVM) and injects for scripts (injectDbRefs /
    // buildDbPreamble): Db_<Name> class, bare schema-named global, generic db<N> global, and
    // the get_* accessors — the emitter and engine MUST agree on these.
    std::ostringstream dbs_out;
    std::ostringstream globals_out;
    for (const auto& [num, db] : store.dbs()) {
        const std::string name =
            sgrn::utils::strings::sanitizeIdentifier(db.db_name.empty() ? fmt::format("DB{}", db.db_number) : db.db_name);
        const std::string cls = "Db_" + name;
        emitClass(dbs_out, cls, db.fields, true);
        dbs_out << "\n";
        globals_out << cls << "@ " << name << ";\n";
        globals_out << cls << "@ db" << db.db_number << ";\n";
        globals_out << cls << "@ get_" << name << "();\n";
        globals_out << cls << "@ get_db" << db.db_number << "();\n";
    }

    std::string regenerate = "sclc emit-angelscript";
    if (opts.include_predefined)
        regenerate += " --include-predefined";
    else if (opts.include_shell_api)
        regenerate += " --include-shell-api";

    std::ostringstream out;
    out << "// AUTO-GENERATED by " << regenerate << ". Do not edit.\n";
    out << "// Tooling-only: never loaded by the AngelScript runtime.\n\n";

    // --include-predefined writes as.predefined: the single complete ambient
    // header (native API + schema UDT/DB classes + DB globals) that IDE
    // language servers can pick up. Default schema.as carries only the schema
    // surface; the API then lives in s7shell_api.as (legacy --include-shell-api).
    if (opts.include_predefined) {
        out << "// ---- native s7shell API ----\n\n";
        out << api_out.str() << "\n";
    }

    // Schema UDTs.
    if (!udts_out.str().empty()) {
        out << "// ---- schema UDTs ----\n\n";
        out << udts_out.str() << "\n";
    }

    // DB types + globals (bare declarations matching the runtime preamble).
    if (!dbs_out.str().empty()) {
        out << "// ---- DB types and globals ----\n\n";
        out << dbs_out.str() << "\n";
        out << globals_out.str();
    }

    const std::string filename = opts.include_predefined ? "as.predefined" : "schema.as";
    fs::path schema_path = fs::path(opts.output_dir) / filename;
    {
        std::ofstream ofs(schema_path);
        if (!ofs.is_open())
            return Error("Failed to open " + schema_path.string());
        ofs << out.str();
    }

    // Legacy companion: the bare native API surface (matches `s7shell emit-as`).
    if (opts.include_shell_api) {
        fs::path api_path = fs::path(opts.output_dir) / "s7shell_api.as";
        std::ofstream ofs(api_path);
        if (!ofs.is_open())
            return Error("Failed to open " + api_path.string());
        ofs << SHELL_API_TEMPLATE;
    }

    return {};
}

} // namespace sgrn::scl
