// OpenVChat libvchat — V-Chat 2.0 world files (world.wdb, WDBV version 4).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vchat::wdb {

constexpr char kStamp[4] = {'W', 'D', 'B', 'V'};
constexpr uint32_t kVersion = 4;

constexpr uint8_t kQualityWireframe = 0;
constexpr uint8_t kQualityUnlit = 1;
constexpr uint8_t kQualityFlat = 2;
constexpr uint8_t kQualityGouraud = 3;

constexpr uint8_t kColourFromFace = 0;
constexpr uint8_t kColourFromVertex = 1;

constexpr uint16_t kLightAmbient = 0;
constexpr uint16_t kLightPoint = 1;
constexpr uint16_t kLightSpot = 2;
constexpr uint16_t kLightDirectional = 3;
constexpr uint16_t kLightParallelPoint = 4;

constexpr uint8_t kWrapU = 1;
constexpr uint8_t kWrapV = 2;

using Vec3 = std::array<F32, 3>;
using Vec2 = std::array<F32, 2>;
using Mat4 = std::array<F32, 16>;

inline Mat4 identity_matrix() {
    return Mat4{{
        F32::from_float(1.0f), F32::from_float(0.0f), F32::from_float(0.0f), F32::from_float(0.0f),
        F32::from_float(0.0f), F32::from_float(1.0f), F32::from_float(0.0f), F32::from_float(0.0f),
        F32::from_float(0.0f), F32::from_float(0.0f), F32::from_float(1.0f), F32::from_float(0.0f),
        F32::from_float(0.0f), F32::from_float(0.0f), F32::from_float(0.0f), F32::from_float(1.0f)
    }};
}

struct Wall {
    F64 x1 = 0.0;
    F64 z1 = 0.0;
    F64 x2 = 0.0;
    F64 z2 = 0.0;

    bool operator==(const Wall& o) const {
        return x1 == o.x1 && z1 == o.z1 && x2 == o.x2 && z2 == o.z2;
    }
};

struct Light {
    uint16_t type = kLightAmbient;
    std::array<uint8_t, 2> padding{{0, 0}};
    uint32_t colour = 0xFFFFFFFFu;
    F32 constant = 1.0f;
    F32 linear = 0.0f;
    F32 quadratic = 0.0f;
    F32 penumbra = 0.0f;
    F32 umbra = 0.0f;
};

struct Surface {
    uint32_t colour = 0xFFFFFFFFu;
    std::string texture;
    uint8_t material_flag = 0;
    F32 material_unused = 0.0f;
    F32 specular_power = 0.0f;
};

struct Face {
    std::vector<uint16_t> vertices;
    std::vector<uint16_t> normals;
    uint8_t surface = 0;
    uint8_t flags = 0;
};

struct Mesh {
    std::vector<Vec3> vertices;
    std::vector<Vec3> normals;
    std::vector<Face> faces;
    uint8_t colour_source = kColourFromFace;
    uint8_t quality = kQualityUnlit;
    std::vector<Vec2> uvs;
    std::vector<uint32_t> vertex_colours;
    std::vector<Surface> surfaces;
};

struct Frame {
    std::string name;
    Mat4 transform = identity_matrix();
    Vec3 velocity{{0.0f, 0.0f, 0.0f}};
    Vec3 rotation_axis{{0.0f, 0.0f, 0.0f}};
    F32 rotation_angle = 0.0f;
    std::vector<Mesh> meshes;
    std::vector<Light> lights;
    std::vector<Frame> children;
};

struct World {
    uint32_t background = 0xFF000000u;
    std::vector<Wall> walls;
    F64 top = 0.0;
    F64 bottom = 0.0;
    Frame root;
    uint32_t version = kVersion;

    void walk(const std::function<void(const Frame&, int)>& fn) const;
    void walk_mut(const std::function<void(Frame&, int)>& fn);
    const Frame* find(const std::string& name) const;
    Frame* find(const std::string& name);
    std::vector<std::string> textures() const;
    std::vector<std::string> problems() const;
    std::vector<uint8_t> to_bytes() const;
    void save(const std::string& path) const;
};

World read(const uint8_t* data, size_t size);
World read(const std::vector<uint8_t>& data);
World load(const std::string& path);

} // namespace vchat::wdb
