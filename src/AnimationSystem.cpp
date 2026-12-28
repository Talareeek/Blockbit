#include "../include/AnimationSystem.hpp"
#include "../include/AnimationComponent.hpp"
#include "../include/RenderComponent.hpp"
#include "../include/TransformComponent.hpp"
#include "../include/World.hpp"

void AnimationSystem(World& world, float dt, uint64_t tick)
{
    for(auto& [id, entity] : world.getEntities())
    {
        if(!entity.hasComponent<AnimationComponent>() || !entity.hasComponent<RenderComponent>()) continue;

        if(entity.hasComponent<TransformComponent>()
           && !world.isChunkLoaded(entity.getComponent<TransformComponent>().chunkPosition())) continue;

        auto& animation = entity.getComponent<AnimationComponent>();
        auto& render = entity.getComponent<RenderComponent>();

        auto clip_it = animation.animations.find(animation.currentState);
        if (clip_it == animation.animations.end()) continue;

        auto& clip = clip_it->second;
        const uint32_t prev_frame = animation.currentFrame;
        const bb::IntRect prev_uv = render.uv;

        animation.timer += dt;

        if(animation.timer >= clip.frameTime)
        {
            animation.timer -= clip.frameTime;
            animation.currentFrame++;

            if(animation.currentFrame >= clip.frameCount)
            {
                if(clip.loop)
                    animation.currentFrame = 0;
                else
                    animation.currentFrame = clip.frameCount - 1;
            }
        }

        uint32_t frame = clip.startFrame + animation.currentFrame;

        render.uv =
        {
            {int(frame * animation.frameSize.x), 0},
            animation.frameSize
        };

        if (animation.currentFrame != prev_frame)
            animation.markModified(tick);
        if (render.uv.position != prev_uv.position || render.uv.size != prev_uv.size)
            render.markModified(tick);
    }
}