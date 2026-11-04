#include "noktus/renderer.hpp"

// Each public header stands alone, and a game can implement the interface.
class NoRenderer final : public noktus::Renderer {
public:
    void BeginTick() override {}
    void EndTick() override {}
    void SetCamera(const noktus::Camera &) override {}
    void SetLighting(const noktus::Lighting &) override {}
    void SetPass(noktus::Pass) override {}
    void Draw(const noktus::MeshDraw &) override {}
    void Draw(const noktus::Draw2D &) override {}
    void Draw(std::span<const noktus::Vertex3D>, std::span<const std::uint32_t>, const noktus::MeshDraw &) override {}
};

int main() {
    NoRenderer renderer;
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Sky);
    renderer.EndTick();
    return 0;
}
