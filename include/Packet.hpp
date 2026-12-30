#ifndef PACKET_HPP
#define PACKET_HPP

#include <vector>
#include <cstdint>
#include <cstring>
#include <string>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include "Chunk.hpp"
#include "World.hpp"
#include "Input.hpp"
#include "GameCommon.hpp"
#include "View.hpp"
#include "BBT.hpp"
#include "PlayerIdentity.hpp"
#include "Registry.hpp"

enum class PacketType : uint8_t
{
    Login,

    StatusRequest,
    StatusResponse,

    Initialization,
    Chunk,
    BlockUpdate,
    Snapshot,
    Track,
    StopTracking,

    Input,
    ChatMessage,

    ClientSnapshot,

    OpenView,
    CloseView,
    SetContent,
    ViewEvent,

    // IMPORTANT: new values go at the end. The wire protocol pins packet
    // type IDs by their declaration order (uint8_t), so inserting in the
    // middle would silently remap every subsequent packet and break
    // clients already connected or any saved/pending buffers.
    CommandMessage,

    AdminRequest,
    AdminResponse,

    ParticleBurst,

    // Sent by the server immediately after Initialization and before any
    // chunks/snapshots. Carries the server's live block+item registries
    // (RegistryKey → RuntimeID). Content-bearing packets use full keys, so
    // RuntimeIDs can differ between client and server without corrupting data.
    RegistrySync,

    // Server → client, sent before RegistrySync. Lists every pack the
    // server loaded with its hash so the client can refuse to join when
    // local packs don't match (missing, wrong version, or modified files).
    PackList,

    NotificationOverride,

    SnapshotAck
};

// Admin RPC opcodes. Shared between request and response so the response
// side knows how to decode without carrying extra state.
enum class AdminOp : uint8_t
{
    ListEntities   = 0,
    ReadEntity     = 1,
    WriteEntity    = 2,
    ListBans       = 3,
    ListOperators  = 4,
    AddBan         = 5,
    RemoveBan      = 6,
    AddOperator    = 7,
    RemoveOperator = 8
};

enum class AdminStatus : uint8_t
{
    Ok         = 0,
    Forbidden  = 1,
    NotFound   = 2,
    BadRequest = 3,
    Error      = 4
};

struct AdminRequestPacket
{
    uint32_t request_id;
    AdminOp  op;
    std::vector<uint8_t> payload;
};

struct AdminResponsePacket
{
    uint32_t    request_id;
    AdminOp     op;
    AdminStatus status;
    std::vector<uint8_t> payload;
};

struct InitializationPacket
{
    uint16_t tick_rate;
};

struct RegistrySyncPacket
{
    struct Entry
    {
        RegistryKey key;
        RuntimeID   runtime_id;
    };

    std::vector<Entry> blocks;
    std::vector<Entry> items;
};

struct PackListPacket
{
    struct Entry
    {
        std::string id;
        std::string version;
        uint64_t    hash;
    };

    std::vector<Entry> packs;
};

struct ChunkPacket
{
    Chunk chunk;
};

struct BlockUpdatePacket
{
    bb::Vector2i position;
    Block block;
};

struct SnapshotPacket
{
    uint64_t tick;

    // Highest InputPacket.seq that the server had already applied before
    // producing this snapshot. 0 = none yet. The client uses this to drop
    // acknowledged pending inputs and to replay the rest on top of the
    // authoritative state (reconciliation).
    uint64_t last_input_seq = 0;

    float dayTime;
    uint64_t days;

    WeatherState weather{WeatherState::Clear};

    // True when the server wants the client to discard entities absent from
    // new_entities before applying them. Retried until ACKed so a dropped
    // realtime packet cannot leave the client on a stale baseline.
    bool full_reset = false;

    std::unordered_map<UUID, Tag> new_entities;
    std::unordered_map<UUID, Tag> updated_entities;
    std::unordered_set<UUID> removed_entities;
};

struct TrackPacket
{
    UUID id;
};

struct InputPacket
{
    UUID id;

    uint64_t seq = 0;

    std::vector<Input> inputs;
};

struct LoginPacket
{
    PlayerIdentity identity;
};

struct StatusResponsePacket
{
    std::string name;
    std::string description;
    std::unordered_set<std::string> tags;
    uint8_t icon[8192];

    uint32_t players_amount;
    uint32_t max_players;
    std::unordered_set<std::string> players;
    

    Date date;
    Hour hour;
};

struct ChatMessagePacket
{
    std::wstring message;
};

// Issued by a client to run a server-side slash command. Mirror of
// ChatMessagePacket. Reply (whether success text or CommandException message)
// comes back as a system ChatMessagePacket addressed to the sender.
struct CommandMessagePacket
{
    std::wstring command;
};

struct StopTrackingPacket
{
    
};

struct ClientSnapshotPacket
{
    double cursor_x;
    double cursor_y;
};

struct OpenViewPacket
{
    ViewType type;
};

struct CloseViewPacket
{
};

struct SetContentPacket
{
    uint16_t target;
    std::vector<uint8_t> payload;
};

struct ViewEventPacket
{
    uint16_t sender;
    uint8_t  action;
    std::vector<uint8_t> payload;
};

struct SnapshotAckPacket
{
    uint64_t tick;

    // Client detected an update for an entity it does not know (or explicitly
    // needs a clean baseline after a stall). Server responds with a full_reset
    // snapshot.
    bool request_full_state = false;
};

// One-shot visual effect broadcast. `arg` carries a full block key when the
// effect uses block-specific visuals.
struct ParticleBurstPacket
{
    bb::Vector2<double> position;
    uint16_t            effect;
    uint16_t            count;
    float               spread;
    BlockKey            arg;
};

class PacketWriter
{
private:

    std::vector<char> data;

public:

    PacketWriter() = default;
    explicit PacketWriter(PacketType type);

    void writeBytes(const void* src, std::size_t n);

    template<typename T>
    void write(const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>, "PacketWriter::write requires trivially copyable T");
        writeBytes(&value, sizeof(T));
    }

    template<typename T>
    void writeOptional(const std::optional<T>& value)
    {
        static_assert(std::is_trivially_copyable_v<T>, "PacketWriter::writeOptional requires trivially copyable T");

        write<bool>(value.has_value());

        if(value.has_value())
        {
            write(value.value());
        }
    }

    void writeString(const std::string& s);
    void writeWideString(const std::wstring& s);

    void writeChunk(const Chunk& chunk);

    const std::vector<char>& buffer() const { return data; }
    std::vector<char> release() { return std::move(data); }
};

class PacketReader
{
private:

    const char* ptr;
    const char* end;

public:

    PacketReader(const char* src, std::size_t n) : ptr(src), end(src + n) {}

    void readBytes(void* dst, std::size_t n);

    template<typename T>
    T read()
    {
        static_assert(std::is_trivially_copyable_v<T>, "PacketReader::read requires trivially copyable T");
        T value;
        readBytes(&value, sizeof(T));
        return value;
    }

    template<typename T>
    std::optional<T> readOptional()
    {
        static_assert(std::is_trivially_copyable_v<T>, "PacketReader::readOptional requires trivially copyable T");

        bool has_value = read<bool>();

        if(!has_value) return std::nullopt;

        std::optional<T> optional = read<T>();

        return optional;
    }

    std::string readString();
    std::wstring readWideString();

    Chunk readChunk();

    bool eof() const { return ptr >= end; }
    std::size_t remaining() const { return static_cast<std::size_t>(end - ptr); }
};

std::vector<char> serializePlainPacket(PacketType type);

std::vector<char> serializePacket(const InitializationPacket& p);
std::vector<char> serializePacket(const RegistrySyncPacket& p);
std::vector<char> serializePacket(const PackListPacket& p);
std::vector<char> serializePacket(const ChunkPacket& p);
std::vector<char> serializePacket(const BlockUpdatePacket& p);
std::vector<char> serializePacket(const SnapshotPacket& p);
std::vector<char> serializePacket(const TrackPacket& p);
std::vector<char> serializePacket(const StopTrackingPacket& p);
std::vector<char> serializePacket(const InputPacket& p);
std::vector<char> serializePacket(const StatusResponsePacket& p);
std::vector<char> serializePacket(const LoginPacket& p);
std::vector<char> serializePacket(const ChatMessagePacket& p);
std::vector<char> serializePacket(const CommandMessagePacket& p);
std::vector<char> serializePacket(const ClientSnapshotPacket& p);
std::vector<char> serializePacket(const OpenViewPacket& p);
std::vector<char> serializePacket(const CloseViewPacket& p);
std::vector<char> serializePacket(const SetContentPacket& p);
std::vector<char> serializePacket(const ViewEventPacket& p);
std::vector<char> serializePacket(const AdminRequestPacket& p);
std::vector<char> serializePacket(const AdminResponsePacket& p);
std::vector<char> serializePacket(const ParticleBurstPacket& p);

InitializationPacket deserializeInitialization(PacketReader& r);
RegistrySyncPacket   deserializeRegistrySync(PacketReader& r);
PackListPacket       deserializePackList(PacketReader& r);
ChunkPacket deserializeChunk(PacketReader& r);
BlockUpdatePacket    deserializeBlockUpdate(PacketReader& r);
SnapshotPacket       deserializeSnapshot(PacketReader& r);
TrackPacket          deserializeTrack(PacketReader& r);
InputPacket          deserializeInput(PacketReader& r);
StatusResponsePacket deserializeStatusResponse(PacketReader& r);
LoginPacket deserializeLogin(PacketReader& r);
ChatMessagePacket deserializeChatMessage(PacketReader& r);
CommandMessagePacket deserializeCommandMessage(PacketReader& r);
ClientSnapshotPacket deserializeClientSnapshot(PacketReader& r);

OpenViewPacket deserializeOpenView(PacketReader& r);
CloseViewPacket deserializeCloseView(PacketReader& r);
SetContentPacket deserializeSetContent(PacketReader& r);
ViewEventPacket deserializeViewEvent(PacketReader& r);

AdminRequestPacket  deserializeAdminRequest(PacketReader& r);
AdminResponsePacket deserializeAdminResponse(PacketReader& r);

ParticleBurstPacket deserializeParticleBurst(PacketReader& r);

std::vector<char> serializePacket(const SnapshotAckPacket& p);
SnapshotAckPacket deserializeSnapshotAck(PacketReader& r);

#endif // PACKET_HPP
