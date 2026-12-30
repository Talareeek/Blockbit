#ifndef TRANSFORM_COMPONENT_HPP
#define TRANSFORM_COMPONENT_HPP

#include "Component.hpp"

#include "GameCommon.hpp"

#include "Platform.hpp"

#include "Platform.hpp"

#include <string>
#include <sstream>

struct TransformComponent : public Component
{
    bb::Vector2<double> position;
    bb::Vector2<double> size;
    bb::Angle rotation;

    bb::Vector2<double> previous_position;

    bb::Vector2<double> render_position;

    void teleport(const bb::Vector2<double>& position, uint64_t tick);
    void move(const bb::Vector2<double>& offset, uint64_t tick);

    TransformComponent() = default;

    TransformComponent(const bb::Vector2<double> position, const bb::Vector2<double> size, const bb::Angle rotation)
    {
        this->position = position;
        this->size = size;
        this->rotation = rotation;

        render_position = position;
    }

    TransformComponent(const bb::Vector2<double> center, const bb::Vector2<double> size)
    {
        position = center - size / 2.0;
        this->size = size;

        render_position = position;
    }

    bb::Vector2<double> center() const
    {
        return position + size / 2.0;
    }

    bb::Vector2<double> renderCenter() const
    {
        return render_position + size / 2.0;
    }


    std::string serialize()
    {
        std::string output;

        output += std::to_string(position.x) + ' ' + std::to_string(position.y) + '\n';
        output += std::to_string(size.x) + ' ' + std::to_string(size.y) + '\n';
        output += std::to_string(rotation.asDegrees()) + '\n';

        return output;
    }

    void deserialize(const std::string& data)
    {
        std::istringstream iss(data);
        std::string line;

        std::getline(iss, line);
        std::istringstream positionStream(line);
        positionStream >> position.x >> position.y;

        std::getline(iss, line);
        std::istringstream sizeStream(line);
        sizeStream >> size.x >> size.y;

        std::getline(iss, line);
        std::istringstream rotationStream(line);
        float rotationDegrees;
        rotationStream >> rotationDegrees;
        rotation = bb::degrees(rotationDegrees);
    }

    std::string name() const override
    {
        return "TransformComponent";
    }

    Tag serializeForStorage() const override
    {
        TagCompound compound;

        compound["position"] = Tag(position);
        compound["size"] = Tag(size);

        compound["rotation"] = Tag(rotation.asDegrees());

        return Tag(compound);
    }

    void deserializeFromStorage(const Tag& tag) override
    {
        position = tag["position"].get<bb::Vector2<double>>();
        size = tag["size"].get<bb::Vector2<double>>();

        rotation = bb::degrees(tag["rotation"].get<float>());

        render_position = position;
    }

    int chunkPosition() const
    {
        return static_cast<int>(std::floor(position.x) / 16);
    }

    int previousChunkPosition() const
    {
        return positionToChunk(previous_position);
    }

    bool movedBetweenChunks() const
    {
        return chunkPosition() != previousChunkPosition();
    }

    bool moved() const
    {
        return position != previous_position;
    }

    bool intersects(bb::Vector2<double> position, bb::Vector2<double> size) const
    {
        bb::Rect<double> this_rect(this->position, this->size);
        bb::Rect<double> other_rect(position, size);

        return this_rect.findIntersection(other_rect).has_value();
    }

    std::unique_ptr<Component> clone() const override
    {
        return std::make_unique<TransformComponent>(*this);
    }
};

#endif // TRANSFORM_COMPONENT_HPP