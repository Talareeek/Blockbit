#include "../include/Packet.hpp"
#include "../include/Notification.hpp"

PacketWriter::PacketWriter(PacketType type)
{
    uint8_t t = static_cast<uint8_t>(type);
    writeBytes(&t, sizeof(t));
}

void PacketWriter::writeBytes(const void* src, std::size_t n)
{
    const char* bytes = static_cast<const char*>(src);
    data.insert(data.end(), bytes, bytes + n);
}

void PacketWriter::writeString(const std::string& s)
{
    uint32_t len = static_cast<uint32_t>(s.size());
    write(len);
    writeBytes(s.data(), len);
}

void PacketReader::readBytes(void* dst, std::size_t n)
{
    if (ptr + n > end)
        throw std::runtime_error("PacketReader: out of data");
    std::memcpy(dst, ptr, n);
    ptr += n;
}

std::string PacketReader::readString()
{
    uint32_t len = read<uint32_t>();
    if (ptr + len > end)
        throw std::runtime_error("PacketReader: string out of bounds");
    std::string s(ptr, ptr + len);
    ptr += len;
    return s;
}

// Wide strings are serialized as UTF-8 on the wire so the format is
// identical regardless of whether wchar_t is 16 bits (Windows) or 32 bits
// (Linux/most Unix). Payload: uint32_t byte length, then UTF-8 bytes.

void PacketWriter::writeWideString(const std::wstring& s)
{
    std::string utf8;
    utf8.reserve(s.size());

    for (std::size_t i = 0; i < s.size(); i++)
    {
        uint32_t cp = static_cast<uint32_t>(s[i]);

        if constexpr (sizeof(wchar_t) == 2)
        {
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size())
            {
                uint32_t low = static_cast<uint32_t>(s[i + 1]);
                if (low >= 0xDC00 && low <= 0xDFFF)
                {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i++;
                }
            }
        }

        if (cp < 0x80)
        {
            utf8.push_back(static_cast<char>(cp));
        }
        else if (cp < 0x800)
        {
            utf8.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            utf8.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            utf8.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            utf8.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            utf8.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            utf8.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            utf8.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    uint32_t len = static_cast<uint32_t>(utf8.size());
    write(len);
    writeBytes(utf8.data(), len);
}

std::wstring PacketReader::readWideString()
{
    uint32_t len = read<uint32_t>();
    if (ptr + len > end)
        throw std::runtime_error("PacketReader: wide string out of bounds");

    const char* data = ptr;
    ptr += len;

    std::wstring result;
    result.reserve(len);

    std::size_t i = 0;
    while (i < len)
    {
        uint8_t b = static_cast<uint8_t>(data[i]);
        uint32_t cp = 0;

        if (b < 0x80)
        {
            cp = b;
            i += 1;
        }
        else if ((b & 0xE0) == 0xC0)
        {
            if (i + 1 >= len) throw std::runtime_error("readWideString: truncated UTF-8");
            cp  = (b & 0x1F) << 6;
            cp |= (static_cast<uint8_t>(data[i + 1]) & 0x3F);
            i += 2;
        }
        else if ((b & 0xF0) == 0xE0)
        {
            if (i + 2 >= len) throw std::runtime_error("readWideString: truncated UTF-8");
            cp  = (b & 0x0F) << 12;
            cp |= (static_cast<uint8_t>(data[i + 1]) & 0x3F) << 6;
            cp |= (static_cast<uint8_t>(data[i + 2]) & 0x3F);
            i += 3;
        }
        else if ((b & 0xF8) == 0xF0)
        {
            if (i + 3 >= len) throw std::runtime_error("readWideString: truncated UTF-8");
            cp  = (b & 0x07) << 18;
            cp |= (static_cast<uint8_t>(data[i + 1]) & 0x3F) << 12;
            cp |= (static_cast<uint8_t>(data[i + 2]) & 0x3F) << 6;
            cp |= (static_cast<uint8_t>(data[i + 3]) & 0x3F);
            i += 4;
        }
        else
        {
            throw std::runtime_error("readWideString: invalid UTF-8 lead byte");
        }

        if constexpr (sizeof(wchar_t) == 2)
        {
            if (cp >= 0x10000)
            {
                cp -= 0x10000;
                result.push_back(static_cast<wchar_t>(0xD800 | (cp >> 10)));
                result.push_back(static_cast<wchar_t>(0xDC00 | (cp & 0x3FF)));
            }
            else
            {
                result.push_back(static_cast<wchar_t>(cp));
            }
        }
        else
        {
            result.push_back(static_cast<wchar_t>(cp));
        }
    }

    return result;
}

// Palette + indexes keep chunks compact while each palette entry carries a
// full block key, so runtime registry ordering never affects world packets.
void PacketWriter::writeChunk(const Chunk& chunk)
{
    write(chunk.chunk_position);
    writeBytes(chunk.climates, CHUNK_WIDTH * sizeof(Climate));
    writeBytes(chunk.biomes, CHUNK_WIDTH * sizeof(Biome));

    constexpr int kCells = CHUNK_WIDTH * CHUNK_HEIGHT;

    std::unordered_map<BlockKey, uint8_t> seen;
    std::vector<BlockKey> palette;
    std::vector<uint8_t>  indexes(kCells);
    std::vector<uint16_t> metadata(kCells);
    palette.reserve(32);

    for (int y = 0, cell = 0; y < CHUNK_HEIGHT; ++y)
    {
        for (int x = 0; x < CHUNK_WIDTH; ++x, ++cell)
        {
            const Block& b = chunk.blocks[y][x];
            const BlockKey& key = b.id.empty() ? Blocks::Air : b.id;
            auto [it, inserted] = seen.try_emplace(key, static_cast<uint8_t>(palette.size()));
            if (inserted)
            {
                if (palette.size() >= 256)
                    throw std::runtime_error("writeChunk: palette overflow (> 256 unique blocks per chunk)");
                palette.push_back(key);
            }
            indexes[cell]  = it->second;
            metadata[cell] = b.metadata;
        }
    }

    write(static_cast<uint16_t>(palette.size()));
    for (const auto& key : palette) writeString(key);
    writeBytes(indexes.data(), indexes.size());
    writeBytes(metadata.data(), metadata.size() * sizeof(uint16_t));

    write(static_cast<uint32_t>(chunk.entity_ids.size()));

    for (auto& id : chunk.entity_ids)
    {
        write(id);
    }
}

Chunk PacketReader::readChunk()
{
    Chunk chunk;

    chunk.chunk_position = read<int>();
    readBytes(chunk.climates, CHUNK_WIDTH * sizeof(Climate));
    readBytes(chunk.biomes, CHUNK_WIDTH * sizeof(Biome));

    const uint16_t palette_size = read<uint16_t>();
    std::vector<BlockKey> palette(palette_size);
    for (auto& key : palette) key = readString();

    constexpr int kCells = CHUNK_WIDTH * CHUNK_HEIGHT;
    std::vector<uint8_t>  indexes(kCells);
    std::vector<uint16_t> metadata(kCells);
    readBytes(indexes.data(), kCells);
    readBytes(metadata.data(), kCells * sizeof(uint16_t));

    for (int y = 0, cell = 0; y < CHUNK_HEIGHT; ++y)
    {
        for (int x = 0; x < CHUNK_WIDTH; ++x, ++cell)
        {
            const uint8_t idx = indexes[cell];
            if (idx >= palette.size())
                throw std::runtime_error("readChunk: palette index out of range");
            chunk.blocks[y][x].id       = palette[idx];
            chunk.blocks[y][x].metadata = metadata[cell];
        }
    }

    uint32_t size = read<uint32_t>();

    for(uint32_t i = 0; i < size; i++)
    {
        chunk.entity_ids.insert(read<UUID>());
    }

    chunk.meshDirty = true;
    chunk.generated = true;

    return chunk;
}

// ----- serialize -----

std::vector<char> serializePlainPacket(PacketType type)
{
    return PacketWriter(type).release();
}

std::vector<char> serializePacket(const InitializationPacket& p)
{
    PacketWriter w(PacketType::Initialization);
    w.write<uint16_t>(p.tick_rate);
    return w.release();
}

std::vector<char> serializePacket(const PackListPacket& p)
{
    PacketWriter w(PacketType::PackList);
    w.write<uint32_t>(static_cast<uint32_t>(p.packs.size()));
    for (const auto& e : p.packs)
    {
        w.writeString(e.id);
        w.writeString(e.version);
        w.write<uint64_t>(e.hash);
    }
    return w.release();
}

std::vector<char> serializePacket(const RegistrySyncPacket& p)
{
    PacketWriter w(PacketType::RegistrySync);

    auto writeList = [&](const std::vector<RegistrySyncPacket::Entry>& list)
    {
        w.write<uint32_t>(static_cast<uint32_t>(list.size()));
        for (const auto& e : list)
        {
            w.write<uint16_t>(e.runtime_id);
            w.writeString(e.key);
        }
    };

    writeList(p.blocks);
    writeList(p.items);
    return w.release();
}

std::vector<char> serializePacket(const ChunkPacket& p)
{
    PacketWriter writer(PacketType::Chunk);
    writer.writeChunk(p.chunk);
    return writer.release();
}

std::vector<char> serializePacket(const BlockUpdatePacket& p)
{
    PacketWriter w(PacketType::BlockUpdate);
    w.write<int32_t>(static_cast<int32_t>(p.position.x));
    w.write<int32_t>(static_cast<int32_t>(p.position.y));
    w.writeString(p.block.id);
    w.write(p.block.metadata);
    return w.release();
}

static void writeTagBlob(PacketWriter& w, const Tag& tag)
{
    std::vector<uint8_t> blob;
    tag.save(blob, "");

    w.write<uint32_t>(static_cast<uint32_t>(blob.size()));
    w.writeBytes(blob.data(), blob.size());
}

static Tag readTagBlob(PacketReader& r)
{
    uint32_t size = r.read<uint32_t>();
    if (size > 16 * 1024 * 1024) throw std::runtime_error("Snapshot: tag blob too large");

    std::vector<uint8_t> blob(size);
    if (size > 0) r.readBytes(blob.data(), size);

    size_t position = 0;
    return Tag::load(blob, position);
}

std::vector<char> serializePacket(const SnapshotPacket& p)
{
    PacketWriter w(PacketType::Snapshot);

    w.write(p.tick);
    w.write(p.last_input_seq);
    w.write(p.dayTime);
    w.write(p.days);
    w.write(p.weather);
    w.write<uint8_t>(p.full_reset ? 1 : 0);

    w.write<uint32_t>(static_cast<uint32_t>(p.new_entities.size()));
    for (const auto& [id, tag] : p.new_entities)
    {
        w.write(id);
        writeTagBlob(w, tag);
    }

    w.write<uint32_t>(static_cast<uint32_t>(p.updated_entities.size()));
    for (const auto& [id, tag] : p.updated_entities)
    {
        w.write(id);
        writeTagBlob(w, tag);
    }

    w.write<uint32_t>(static_cast<uint32_t>(p.removed_entities.size()));
    for (const UUID& id : p.removed_entities)
    {
        w.write(id);
    }

    return w.release();
}

std::vector<char> serializePacket(const TrackPacket& p)
{
    PacketWriter w(PacketType::Track);
    w.write(p.id);
    return w.release();
}

std::vector<char> serializePacket(const StopTrackingPacket& p)
{
    PacketWriter w(PacketType::StopTracking);
    return w.release();
}

static void writeInput(PacketWriter& w, const Input& in)
{
    w.write<uint8_t>(static_cast<uint8_t>(in.type));

    switch (in.type)
    {
        case InputType::USE_START:
        case InputType::ATTACK_START:
        case InputType::USE_STOP:
        case InputType::ATTACK_STOP:
        case InputType::JUMP:
        case InputType::OPEN_INVENTORY:
            break;
        case InputType::CHANGE_SLOT:
        {
            auto data = std::get<ChangeSlotData>(in.value);

            w.write<bool>(data.scroll);
            w.write<int8_t>(data.value);
            break;
        }
        case InputType::DROP:
        {
            w.write<bool>(std::get<bool>(in.value));
            break;
        }
        case InputType::MOVE:
        {
            auto move = std::get<MoveData>(in.value);
            w.write(move.direction);
            w.write<bool>(move.sprint);
            break;
        }
    }
}

static Input readInput(PacketReader& r)
{
    Input in{};
    in.type = static_cast<InputType>(r.read<uint8_t>());

    switch (in.type)
    {
        case InputType::MOVE:
        {
            MoveData move;
            move.direction = r.read<bb::Vector2<double>>();
            move.sprint = r.read<bool>();
            in.value = move;
            break;
        }
        case InputType::CHANGE_SLOT:
        {
            ChangeSlotData data;

            data.scroll = r.read<bool>();
            data.value = r.read<int8_t>();

            in.value = data;
            break;
        }
        case InputType::DROP:
        {
            in.value = r.read<bool>();
            break;
        }
        case InputType::ATTACK_STOP:
        case InputType::USE_STOP:
        case InputType::USE_START:
        case InputType::ATTACK_START:
        case InputType::JUMP:
        case InputType::OPEN_INVENTORY:
        {
            break;
        }
        default:
            throw std::runtime_error("readInput: unknown InputType");
    }

    return in;
}

std::vector<char> serializePacket(const InputPacket& p)
{
    PacketWriter w(PacketType::Input);
    w.write(p.id);
    w.write(p.seq);

    uint32_t count = static_cast<uint32_t>(p.inputs.size());
    w.write(count);

    for (const auto& in : p.inputs) writeInput(w, in);

    return w.release();
}

std::vector<char> serializePacket(const StatusResponsePacket& p)
{
    PacketWriter writer(PacketType::StatusResponse);
    writer.writeString(p.name);
    writer.writeString(p.description);
    writer.writeBytes(p.icon, 8192);

    writer.write(static_cast<uint32_t>(p.tags.size()));
    for(const auto& tag : p.tags)
    {
        writer.writeString(tag);
    } 

    writer.write(p.players_amount);
    writer.write(p.max_players);

    writer.write(static_cast<uint32_t>(p.players.size()));
    for(const auto& nickname : p.players)
    {
        writer.writeString(nickname);
    }    

    writer.write(p.date.day);
    writer.write(static_cast<uint8_t>(p.date.month));
    writer.write(p.date.year);

    writer.write(p.hour.hours);
    writer.write(p.hour.minutes);

    return writer.release();
}

std::vector<char> serializePacket(const LoginPacket& p)
{
    PacketWriter writer(PacketType::Login);
    writer.write(p.identity.id);
    writer.writeString(p.identity.display_name);

    return writer.release();
}

std::vector<char> serializePacket(const ChatMessagePacket& p)
{
    PacketWriter writer(PacketType::ChatMessage);

    writer.writeWideString(p.message);

    return writer.release();
}

std::vector<char> serializePacket(const CommandMessagePacket& p)
{
    PacketWriter writer(PacketType::CommandMessage);

    writer.writeWideString(p.command);

    return writer.release();
}

std::vector<char> serializePacket(const ClientSnapshotPacket& p)
{
    PacketWriter writer(PacketType::ClientSnapshot);

    writer.write(p.cursor_x);
    writer.write(p.cursor_y);

    return writer.release();
}

std::vector<char> serializePacket(const OpenViewPacket& p)
{
    PacketWriter writer(PacketType::OpenView);

    writer.write(p.type);

    return writer.release();
}

std::vector<char> serializePacket(const CloseViewPacket& p)
{
    return PacketWriter(PacketType::CloseView).release();
}

std::vector<char> serializePacket(const SetContentPacket& p)
{
    PacketWriter writer(PacketType::SetContent);

    writer.write(p.target);
    writer.write<uint32_t>(static_cast<uint32_t>(p.payload.size()));
    if (!p.payload.empty()) writer.writeBytes(p.payload.data(), p.payload.size());

    return writer.release();
}

std::vector<char> serializePacket(const ViewEventPacket& p)
{
    PacketWriter writer(PacketType::ViewEvent);

    writer.write(p.sender);
    writer.write(p.action);
    writer.write<uint32_t>(static_cast<uint32_t>(p.payload.size()));
    if (!p.payload.empty()) writer.writeBytes(p.payload.data(), p.payload.size());

    return writer.release();
}


// ----- deserialize -----
// The type byte is consumed by the network layer before these are called,
// so the reader points directly at the payload.

PackListPacket deserializePackList(PacketReader& r)
{
    PackListPacket p;
    const uint32_t count = r.read<uint32_t>();
    p.packs.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        PackListPacket::Entry e;
        e.id      = r.readString();
        e.version = r.readString();
        e.hash    = r.read<uint64_t>();
        p.packs.push_back(std::move(e));
    }
    return p;
}

RegistrySyncPacket deserializeRegistrySync(PacketReader& r)
{
    RegistrySyncPacket p;

    auto readList = [&](std::vector<RegistrySyncPacket::Entry>& out)
    {
        const uint32_t count = r.read<uint32_t>();
        out.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            out[i].runtime_id = r.read<uint16_t>();
            out[i].key        = r.readString();
        }
    };

    readList(p.blocks);
    readList(p.items);
    return p;
}

InitializationPacket deserializeInitialization(PacketReader& r)
{
    InitializationPacket p;
    p.tick_rate = r.read<uint16_t>();
    return p;
}

ChunkPacket deserializeChunk(PacketReader& r)
{
    ChunkPacket p;
    p.chunk = r.readChunk();
    return p;
}

BlockUpdatePacket deserializeBlockUpdate(PacketReader& r)
{
    BlockUpdatePacket p;
    p.position.x = r.read<int32_t>();
    p.position.y = r.read<int32_t>();
    p.block.id = r.readString();
    p.block.metadata = r.read<uint16_t>();
    return p;
}

SnapshotPacket deserializeSnapshot(PacketReader& r)
{
    SnapshotPacket p;

    p.tick = r.read<uint64_t>();
    p.last_input_seq = r.read<uint64_t>();
    p.dayTime = r.read<float>();
    p.days = r.read<uint64_t>();
    p.weather = r.read<WeatherState>();
    p.full_reset = r.read<uint8_t>() != 0;

    uint32_t new_count = r.read<uint32_t>();
    if (new_count > 100000) throw std::runtime_error("Snapshot: new entity count too large");
    for (uint32_t i = 0; i < new_count; i++)
    {
        UUID id = r.read<UUID>();
        p.new_entities.emplace(id, readTagBlob(r));
    }

    uint32_t updated_count = r.read<uint32_t>();
    if (updated_count > 100000) throw std::runtime_error("Snapshot: update entity count too large");
    for (uint32_t i = 0; i < updated_count; i++)
    {
        UUID id = r.read<UUID>();
        p.updated_entities.emplace(id, readTagBlob(r));
    }

    uint32_t removed_count = r.read<uint32_t>();
    if (removed_count > 100000) throw std::runtime_error("Snapshot: removed entity count too large");
    for (uint32_t i = 0; i < removed_count; i++)
    {
        p.removed_entities.insert(r.read<UUID>());
    }

    return p;
}

TrackPacket deserializeTrack(PacketReader& r)
{
    TrackPacket p;
    p.id = r.read<UUID>();
    return p;
}

InputPacket deserializeInput(PacketReader& r)
{
    InputPacket p;
    p.id = r.read<UUID>();
    p.seq = r.read<uint64_t>();

    uint32_t count = r.read<uint32_t>();
    if (count > 1024) throw std::runtime_error("InputPacket: input batch too large");

    p.inputs.reserve(count);
    for (uint32_t i = 0; i < count; i++) p.inputs.push_back(readInput(r));

    return p;
}

StatusResponsePacket deserializeStatusResponse(PacketReader& r)
{
    StatusResponsePacket p;

    p.name = r.readString();
    p.description = r.readString();
    r.readBytes(p.icon, sizeof(p.icon));

    const uint32_t tag_count = r.read<uint32_t>();
    if (tag_count > 10000) throw std::runtime_error("StatusResponse: tag count too large");
    for (uint32_t i = 0; i < tag_count; ++i)
    {
        p.tags.insert(r.readString());
    }

    p.players_amount = r.read<uint32_t>();
    p.max_players = r.read<uint32_t>();

    const uint32_t player_count = r.read<uint32_t>();
    if (player_count > 10000) throw std::runtime_error("StatusResponse: player count too large");
    for (uint32_t i = 0; i < player_count; ++i)
    {
        p.players.insert(r.readString());
    }

    p.date.day = r.read<uint8_t>();
    p.date.month = static_cast<Date::Month>(r.read<uint8_t>());
    p.date.year = r.read<uint32_t>();

    p.hour.hours = r.read<uint8_t>();
    p.hour.minutes = r.read<uint8_t>();

    return p;
}

LoginPacket deserializeLogin(PacketReader& r)
{
    LoginPacket p;

    p.identity.id           = r.read<uint64_t>();
    p.identity.display_name = r.readString();

    return p;
}

ChatMessagePacket deserializeChatMessage(PacketReader& r)
{
    ChatMessagePacket p;
    p.message = r.readWideString();
    return p;
}

CommandMessagePacket deserializeCommandMessage(PacketReader& r)
{
    CommandMessagePacket p;
    p.command = r.readWideString();
    return p;
}

ClientSnapshotPacket deserializeClientSnapshot(PacketReader& r)
{
    ClientSnapshotPacket packet;

    packet.cursor_x = r.read<double>();
    packet.cursor_y = r.read<double>();

    return packet;
}

OpenViewPacket deserializeOpenView(PacketReader& r)
{
    OpenViewPacket p;
    p.type = r.read<ViewType>();
    return p;
}

CloseViewPacket deserializeCloseView(PacketReader& r)
{
    return CloseViewPacket();
}

SetContentPacket deserializeSetContent(PacketReader& r)
{
    SetContentPacket p;

    p.target = r.read<uint16_t>();

    uint32_t size = r.read<uint32_t>();
    if (size > 16 * 1024 * 1024) throw std::runtime_error("SetContent: payload too large");

    p.payload.resize(size);
    if (size > 0) r.readBytes(p.payload.data(), size);

    return p;
}

ViewEventPacket deserializeViewEvent(PacketReader& r)
{
    ViewEventPacket p;

    p.sender = r.read<uint16_t>();
    p.action = r.read<uint8_t>();

    uint32_t size = r.read<uint32_t>();
    if (size > 16 * 1024 * 1024) throw std::runtime_error("ViewEvent: payload too large");

    p.payload.resize(size);
    if (size > 0) r.readBytes(p.payload.data(), size);

    return p;
}

std::vector<char> serializePacket(const AdminRequestPacket& p)
{
    PacketWriter w(PacketType::AdminRequest);
    w.write(p.request_id);
    w.write(p.op);
    w.write<uint32_t>(static_cast<uint32_t>(p.payload.size()));
    if (!p.payload.empty()) w.writeBytes(p.payload.data(), p.payload.size());
    return w.release();
}

std::vector<char> serializePacket(const AdminResponsePacket& p)
{
    PacketWriter w(PacketType::AdminResponse);
    w.write(p.request_id);
    w.write(p.op);
    w.write(p.status);
    w.write<uint32_t>(static_cast<uint32_t>(p.payload.size()));
    if (!p.payload.empty()) w.writeBytes(p.payload.data(), p.payload.size());
    return w.release();
}

AdminRequestPacket deserializeAdminRequest(PacketReader& r)
{
    AdminRequestPacket p;
    p.request_id = r.read<uint32_t>();
    p.op         = r.read<AdminOp>();

    uint32_t size = r.read<uint32_t>();
    if (size > 16 * 1024 * 1024) throw std::runtime_error("AdminRequest: payload too large");
    p.payload.resize(size);
    if (size > 0) r.readBytes(p.payload.data(), size);
    return p;
}

AdminResponsePacket deserializeAdminResponse(PacketReader& r)
{
    AdminResponsePacket p;
    p.request_id = r.read<uint32_t>();
    p.op         = r.read<AdminOp>();
    p.status     = r.read<AdminStatus>();

    uint32_t size = r.read<uint32_t>();
    if (size > 16 * 1024 * 1024) throw std::runtime_error("AdminResponse: payload too large");
    p.payload.resize(size);
    if (size > 0) r.readBytes(p.payload.data(), size);
    return p;
}

std::vector<char> serializePacket(const ParticleBurstPacket& p)
{
    PacketWriter w(PacketType::ParticleBurst);
    w.write(p.position);
    w.write(p.effect);
    w.write(p.count);
    w.write(p.spread);
    w.writeString(p.arg);
    return w.release();
}

ParticleBurstPacket deserializeParticleBurst(PacketReader& r)
{
    ParticleBurstPacket p;
    p.position = r.read<bb::Vector2<double>>();
    p.effect   = r.read<uint16_t>();
    p.count    = r.read<uint16_t>();
    p.spread   = r.read<float>();
    p.arg      = r.readString();
    return p;
}

std::vector<char> serializePacket(const SnapshotAckPacket& p)
{
    PacketWriter w(PacketType::SnapshotAck);
    w.write(p.tick);
    w.write<uint8_t>(p.request_full_state ? 1 : 0);
    return w.release();
}

SnapshotAckPacket deserializeSnapshotAck(PacketReader& r)
{
    SnapshotAckPacket p;
    p.tick = r.read<uint64_t>();
    p.request_full_state = r.read<uint8_t>() != 0;
    return p;
}