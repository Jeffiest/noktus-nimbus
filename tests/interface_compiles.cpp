#include "noktus/renderer.hpp"

// Each public header stands alone, and a game can implement the interface.
class NoRenderer final : public noktus::Renderer {
public:
    noktus::TextureId CreateTexture(const noktus::TextureDesc &) override { return noktus::TextureId::None; }
    void UpdateTexture(noktus::TextureId, std::uint32_t, const noktus::TexelRect &, std::span<const std::uint8_t>) override {}
    void Resize(std::uint32_t, std::uint32_t) override {}
    void SetLayout(const noktus::FrameLayout &) override {}
    void CutMotion() override {}
    void CutCameraMotion() override {}
    void DrawBetweenTicks(float) override {}
    void DestroyTexture(noktus::TextureId) override {}
    noktus::MeshId CreateMesh(std::span<const noktus::Vertex3D>, std::span<const std::uint32_t>) override { return noktus::MeshId::None; }
    void UpdateMesh(noktus::MeshId, std::uint32_t, std::span<const noktus::Vertex3D>) override {}
    void DestroyMesh(noktus::MeshId) override {}
    noktus::MeshId CreateSkinnedMesh(std::span<const noktus::Vertex3D>, std::span<const std::uint32_t>, std::span<const noktus::SkinWeights>,
                                     std::span<const noktus::Mat4>, std::span<const std::int32_t>) override {
        return noktus::MeshId::None;
    }
    void PoseMesh(noktus::MeshId, std::span<const noktus::Mat4>, std::span<const noktus::MorphWeight>) override {}
    void MorphMesh(noktus::MeshId, std::span<const noktus::Vec3>, std::uint32_t) override {}
    void BeginTick() override {}
    void EndTick() override {}
    void SetCamera(const noktus::Camera &) override {}
    void SetSceneLight(const noktus::SceneLight &) override {}
    void AddPointLight(const noktus::PointLight &) override {}
    void AddGlow(const noktus::Glow &) override {}
    void AddFire(const noktus::Fire &) override {}
    void AddContactShadow(const noktus::ContactShadow &) override {}
    void SetSun(const noktus::Sun &) override {}
    void SetWind(const noktus::Wind &) override {}
    void SetPlayer(const noktus::Vec3 &) override {}
    void SetGrassCeiling(float) override {}
    void AddPush(const noktus::Push &) override {}
    noktus::SurfaceId Surface(const noktus::SurfaceDesc &) override { return noktus::SurfaceId::None; }
    void DrawTo(noktus::SurfaceId) override {}
    void GrabScreen(noktus::SurfaceId) override {}
    bool CopySceneDepth(const noktus::Rect &) override { return false; }
    noktus::TextureId SurfaceTexture(noktus::SurfaceId) override { return noktus::TextureId::None; }
    noktus::TextureId LastFrame() override { return noktus::TextureId::None; }
    void Blit(noktus::TextureId, const noktus::TexelRect &, noktus::TextureId, const noktus::TexelRect &, noktus::Filter) override {}
    void SetPass(noktus::Pass) override {}
    void BeginStep(noktus::Step) override {}
    void EndStep() override {}
    void Clear(const noktus::Color &, bool, float, bool, const std::optional<noktus::Rect> &) override {}
    void ClearShadowVolumes() override {}
    void ApplyFocus(const noktus::Focus &) override {}
    void ApplyHeat(std::span<const noktus::HeatSource>) override {}
    void EndLinearLight() override {}
    void ReadDepth(std::uint32_t, const noktus::Rect &) override {}
    std::optional<float> DepthResult(std::uint32_t) const override { return std::nullopt; }
    float                Shelter(const noktus::Vec3 &, const noktus::Vec3 &) const override { return 1.0f; }
    float                Gust(const noktus::Vec3 &, const noktus::Wind &) const override { return 1.0f; }
    std::uint64_t DroppedDraws() const override { return 0; }
    void Draw(const noktus::MeshDraw &) override {}
    void Draw(const noktus::Draw2D &) override {}
    void Draw(std::span<const noktus::Vertex3D>, std::span<const std::uint32_t>, const noktus::MeshDraw &) override {}
};

int main() {
    NoRenderer renderer;
    renderer.BeginTick();
    renderer.SetPass(noktus::Pass::Sky);
    renderer.BeginStep(noktus::Step::Water);
    renderer.EndStep();
    renderer.EndTick();
    return 0;
}
