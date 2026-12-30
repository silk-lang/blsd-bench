#include "scene.hpp"

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <utility>

#include "lines.hpp"

namespace rayb {
namespace {

constexpr std::size_t MaxMaterials = 1000;
constexpr std::size_t MaxLights = 64;
constexpr std::size_t MaxName = 64;

constexpr bool isLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }

bool isName(std::string_view s) {
    return s.size() <= MaxName && !isDigit(s[0]) && std::ranges::all_of(s, [](char c) { return isLetter(c) || isDigit(c); });
}

Vec3 vec(const double* v) { return {v[0], v[1], v[2]}; }
bool hasNegative(Vec3 v) { return v.x < 0.0 || v.y < 0.0 || v.z < 0.0; }

class SceneReader {
public:
    SceneReader(const std::string& path, std::string_view text) : path_(path), lines_(path, text) {}

    Scene read() {
        if (!lines_.next()) throw parseFailure(path_, 0, "missing header");
        if (lines_.keyword() != "raybench" || lines_.args().size() != 1 || lines_.args()[0] != "1")
            throw lines_.failure("expected 'raybench 1' header");
        while (lines_.next()) directive();
        if (scene_.width == 0) throw parseFailure(path_, 0, "missing size");
        if (!hasCamera_) throw parseFailure(path_, 0, "missing camera");
        return std::move(scene_);
    }

private:
    void directive() {
        using Handler = void (SceneReader::*)();
        static constexpr std::pair<std::string_view, Handler> Handlers[] = {
            {"sphere", &SceneReader::sphere},     {"triangle", &SceneReader::triangle}, {"material", &SceneReader::material},
            {"mesh", &SceneReader::mesh},         {"light", &SceneReader::light},       {"ambient", &SceneReader::ambient},
            {"size", &SceneReader::size},         {"camera", &SceneReader::camera},     {"background", &SceneReader::background},
            {"raybench", &SceneReader::header},
        };
        for (const auto& [name, handler] : Handlers)
            if (name == lines_.keyword()) return (this->*handler)();
        throw lines_.failure("unknown directive");
    }

    void header() { throw lines_.failure("duplicate header"); }

    void size() {
        if (scene_.width != 0) throw lines_.failure("duplicate size");
        lines_.expectArgs(2);
        const auto width = parseInt(lines_.args()[0], 1, 4096), height = parseInt(lines_.args()[1], 1, 4096);
        if (!width || !height) throw lines_.failure("bad size");
        scene_.width = *width;
        scene_.height = *height;
    }

    void camera() {
        if (hasCamera_) throw lines_.failure("duplicate camera");
        lines_.expectArgs(10);
        const auto v = lines_.numbers<10>();
        const CameraSettings c{vec(&v[0]), vec(&v[3]), vec(&v[6]), v[9]};
        if (!(0.0 < c.fieldOfView && c.fieldOfView < 180.0)) throw lines_.failure("bad field of view");
        const Vec3 back = c.eye - c.look;
        if (length(back) == 0.0 || length(cross(c.up, normalize(back))) == 0.0) throw lines_.failure("degenerate camera");
        scene_.camera = c;
        hasCamera_ = true;
    }

    void background() {
        lines_.expectArgs(3);
        scene_.background = color(0);
    }

    void ambient() {
        lines_.expectArgs(3);
        const Vec3 a = vec(lines_.numbers<3>().data());
        if (hasNegative(a)) throw lines_.failure("bad intensity");
        scene_.ambient = a;
    }

    void light() {
        lines_.expectArgs(6);
        const auto v = lines_.numbers<6>();
        if (scene_.lights.size() >= MaxLights) throw lines_.failure("too many lights");
        const Light l{vec(&v[0]), vec(&v[3])};
        if (hasNegative(l.intensity)) throw lines_.failure("bad intensity");
        scene_.lights.push_back(l);
    }

    void material() {
        const auto args = lines_.args();
        if (args.size() < 2) throw lines_.failure("wrong number of fields");
        if (!isName(args[0])) throw lines_.failure("bad name");
        if (materials_.contains(args[0])) throw lines_.failure("duplicate material");
        Material m;
        m.kind = materialKind(args[1]);
        if (m.kind == Material::Kind::Glass) {
            lines_.expectArgs(3);
            m.refraction = lines_.numbers<1>(2)[0];
            if (!(1.0 <= m.refraction && m.refraction <= 10.0)) throw lines_.failure("bad index of refraction");
        } else if (m.kind == Material::Kind::Textured) {
            lines_.expectArgs(3);
            checkMaterialCount();
            m.texture = scene_.textures.size();
            scene_.textures.push_back(Texture::read(nextToScene(args[2])));
        } else {
            lines_.expectArgs(5);
            m.color = color(2);
        }
        checkMaterialCount();
        materials_.emplace(args[0], static_cast<std::uint32_t>(scene_.materials.size()));
        scene_.materials.push_back(m);
    }

    void sphere() {
        lines_.expectArgs(5);
        const std::uint32_t material = knownMaterial();
        const auto v = lines_.numbers<4>(1);
        if (v[3] <= 0.0) throw lines_.failure("bad radius");
        addPrimitive({.corners = {vec(v.data())}, .radius = v[3], .material = material});
    }

    void triangle() {
        lines_.expectArgs(10);
        const std::uint32_t material = knownMaterial();
        const auto v = lines_.numbers<9>(1);
        addPrimitive({.corners = {vec(&v[0]), vec(&v[3]), vec(&v[6])}, .material = material});
    }

    void mesh() {
        lines_.expectArgs(2);
        const std::uint32_t material = knownMaterial();
        addMesh(scene_, nextToScene(lines_.args()[1]), material);
    }

    // ---------------------------------------------------------------- parts of lines

    Material::Kind materialKind(std::string_view name) const {
        using enum Material::Kind;
        static constexpr std::pair<std::string_view, Material::Kind> Kinds[] = {
            {"flat", Flat}, {"diffuse", Diffuse}, {"mirror", Mirror}, {"glass", Glass}, {"textured", Textured},
        };
        for (const auto& [text, kind] : Kinds)
            if (text == name) return kind;
        throw lines_.failure("unknown material kind");
    }

    std::uint32_t knownMaterial() const {
        const auto found = materials_.find(lines_.args()[0]);
        if (found == materials_.end()) throw lines_.failure("unknown material");
        return found->second;
    }

    /// Three arguments from 0 to 255, as parts of one.
    Vec3 color(std::size_t from) const {
        std::array<double, 3> c;
        for (std::size_t i = 0; i < 3; i++) {
            const auto v = parseInt(lines_.args()[from + i], 0, 255);
            if (!v) throw lines_.failure("bad color");
            c[i] = *v / 255.0;
        }
        return vec(c.data());
    }

    void checkMaterialCount() const {
        if (scene_.materials.size() >= MaxMaterials) throw lines_.failure("too many materials");
    }

    void addPrimitive(const Primitive& p) {
        if (scene_.primitives.size() >= MaxPrimitives) throw lines_.failure("too many primitives");
        scene_.primitives.push_back(p);
    }

    /// A file beside the scene, unless its path is absolute.
    std::string nextToScene(std::string_view name) const {
        if (name.starts_with('/')) return std::string(name);
        return path_.substr(0, path_.rfind('/') + 1) + std::string(name);
    }

    const std::string& path_;
    LineReader lines_;
    Scene scene_;
    bool hasCamera_ = false;
    std::unordered_map<std::string_view, std::uint32_t> materials_;  // By name. The names are parts of the file.
};

}  // namespace

Scene readScene(const std::string& path) {
    const std::string text = readFile(path);
    return SceneReader(path, text).read();
}

}  // namespace rayb
