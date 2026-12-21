// OpenVChat libvchat — world.wdb reader and writer (WDBV version 4).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/wdb.hpp"

#include <algorithm>
#include <cstring>
#include <set>

namespace vchat::wdb {

namespace {

void check_count(size_t n, const char* what, size_t limit = 0xFFFFu) {
    if (n > limit) {
        throw FormatError("too many " + std::string(what) + ": " + std::to_string(n) +
                          "; the format allows " + std::to_string(limit));
    }
}

std::vector<std::string> mesh_problems(const Mesh& mesh, bool structural_only = false) {
    std::vector<std::string> found;
    const size_t n = mesh.vertices.size();
    if (mesh.uvs.size() != n) {
        found.push_back(std::to_string(mesh.uvs.size()) + " texture coordinates for " +
                        std::to_string(n) + " vertices");
    }
    if (mesh.vertex_colours.size() != n) {
        found.push_back(std::to_string(mesh.vertex_colours.size()) + " vertex colours for " +
                        std::to_string(n) + " vertices");
    }
    const bool has_normals = !mesh.normals.empty();
    for (size_t i = 0; i < mesh.faces.size(); ++i) {
        const auto& face = mesh.faces[i];
        if (face.vertices.empty()) {
            found.push_back("face " + std::to_string(i) + " has no vertices");
        }
        if (has_normals && face.normals.size() != face.vertices.size()) {
            found.push_back("face " + std::to_string(i) + " needs one normal index per corner");
        }
        if (!has_normals && !face.normals.empty()) {
            found.push_back("face " + std::to_string(i) +
                            " has normal indices, but the mesh has no normals");
        }
    }
    if (structural_only) {
        return found;
    }
    for (size_t i = 0; i < mesh.faces.size(); ++i) {
        const auto& face = mesh.faces[i];
        for (uint16_t v : face.vertices) {
            if (v >= n) {
                found.push_back("face " + std::to_string(i) + " uses a vertex the mesh does not have");
                break;
            }
        }
        for (uint16_t k : face.normals) {
            if (k >= mesh.normals.size()) {
                found.push_back("face " + std::to_string(i) + " uses a normal the mesh does not have");
                break;
            }
        }
        if (face.surface >= mesh.surfaces.size()) {
            found.push_back("face " + std::to_string(i) + " uses surface " +
                            std::to_string(face.surface) + ", but the mesh has " +
                            std::to_string(mesh.surfaces.size()));
        }
    }
    return found;
}

Mesh read_mesh(BinaryReader& r) {
    Mesh mesh;
    const uint16_t vcount = r.u16();
    mesh.vertices.resize(vcount);
    for (uint16_t i = 0; i < vcount; ++i) {
        mesh.vertices[i] = {r.f32(), r.f32(), r.f32()};
    }

    const uint16_t ncount = r.u16();
    mesh.normals.resize(ncount);
    for (uint16_t i = 0; i < ncount; ++i) {
        mesh.normals[i] = {r.f32(), r.f32(), r.f32()};
    }

    const uint16_t face_count = r.u16();
    const uint16_t face_bytes = r.u16();
    if (face_bytes % 2 != 0) {
        throw FormatError("face data of " + std::to_string(face_bytes) +
                          " bytes is not a whole number of 16-bit values");
    }
    const uint8_t* fptr = r.take(face_bytes);
    BinaryReader fdata(fptr, face_bytes, "face data");
    const bool has_normals = !mesh.normals.empty();
    mesh.faces.reserve(std::min<size_t>(face_count, face_bytes / 4));
    while (true) {
        const uint16_t corners = fdata.u16();
        if (corners == 0) {
            break;
        }
        Face face;
        face.vertices.resize(corners);
        if (has_normals) {
            face.normals.resize(corners);
        }
        for (uint16_t c = 0; c < corners; ++c) {
            face.vertices[c] = fdata.u16();
            if (has_normals) {
                face.normals[c] = fdata.u16();
            }
        }
        mesh.faces.push_back(std::move(face));
    }
    if (fdata.remaining() != 0) {
        throw FormatError(std::to_string(fdata.remaining()) +
                          " bytes after the end of the face data");
    }
    if (mesh.faces.size() != face_count) {
        throw FormatError("face data holds " + std::to_string(mesh.faces.size()) +
                          " faces, but the mesh says " + std::to_string(face_count));
    }

    mesh.colour_source = r.u8();
    mesh.quality = r.u8();

    mesh.uvs.resize(vcount);
    for (uint16_t i = 0; i < vcount; ++i) {
        mesh.uvs[i] = {r.f32(), r.f32()};
    }

    mesh.vertex_colours.resize(vcount);
    for (uint16_t i = 0; i < vcount; ++i) {
        mesh.vertex_colours[i] = r.u32();
    }

    const uint8_t scount = r.u8();
    mesh.surfaces.resize(scount);
    for (uint8_t i = 0; i < scount; ++i) {
        Surface& s = mesh.surfaces[i];
        s.colour = r.u32();
        s.texture = r.str8();
        s.material_flag = r.u8();
        if (s.material_flag != 0) {
            s.material_unused = r.f32();
            s.specular_power = r.f32();
        }
    }

    for (auto& face : mesh.faces) {
        face.surface = r.u8();
        face.flags = r.u8();
    }
    return mesh;
}

void write_mesh(BinaryWriter& w, const Mesh& mesh) {
    const auto problems = mesh_problems(mesh, true);
    if (!problems.empty()) {
        throw FormatError(problems.front());
    }
    check_count(mesh.vertices.size(), "vertices in one mesh");
    w.u16(static_cast<uint16_t>(mesh.vertices.size()));
    for (const auto& v : mesh.vertices) {
        w.f32(v[0]);
        w.f32(v[1]);
        w.f32(v[2]);
    }
    check_count(mesh.normals.size(), "normals in one mesh");
    w.u16(static_cast<uint16_t>(mesh.normals.size()));
    for (const auto& n : mesh.normals) {
        w.f32(n[0]);
        w.f32(n[1]);
        w.f32(n[2]);
    }
    check_count(mesh.faces.size(), "faces in one mesh");
    w.u16(static_cast<uint16_t>(mesh.faces.size()));

    BinaryWriter fdata;
    const bool has_normals = !mesh.normals.empty();
    for (const auto& face : mesh.faces) {
        check_count(face.vertices.size(), "corners in one face");
        fdata.u16(static_cast<uint16_t>(face.vertices.size()));
        for (size_t i = 0; i < face.vertices.size(); ++i) {
            fdata.u16(face.vertices[i]);
            if (has_normals) {
                fdata.u16(face.normals[i]);
            }
        }
    }
    fdata.u16(0);
    const auto& fbytes = fdata.data();
    check_count(fbytes.size(), "bytes of face data in one mesh (split the mesh)");
    w.u16(static_cast<uint16_t>(fbytes.size()));
    w.bytes(fbytes);

    w.u8(mesh.colour_source);
    w.u8(mesh.quality);
    for (const auto& uv : mesh.uvs) {
        w.f32(uv[0]);
        w.f32(uv[1]);
    }
    for (uint32_t c : mesh.vertex_colours) {
        w.u32(c);
    }
    check_count(mesh.surfaces.size(), "surfaces in one mesh", 0xFFu);
    w.u8(static_cast<uint8_t>(mesh.surfaces.size()));
    for (const auto& s : mesh.surfaces) {
        w.u32(s.colour);
        w.str8(s.texture, "texture name");
        w.u8(s.material_flag);
        if (s.material_flag != 0) {
            w.f32(s.material_unused);
            w.f32(s.specular_power);
        }
    }
    for (const auto& face : mesh.faces) {
        w.u8(face.surface);
        w.u8(face.flags);
    }
}

// Counts come from the file, so reserve only what the bytes that are left could hold.
size_t plausible(size_t count, const BinaryReader& r, size_t bytes_each) {
    return std::min(count, r.remaining() / bytes_each);
}

Frame read_frame(BinaryReader& r, int depth = 0) {
    if (depth >= kMaxFrameDepth) {
        throw FormatError("frames are nested more than " + std::to_string(kMaxFrameDepth) + " deep");
    }
    Frame frame;
    frame.name = r.str8();
    for (size_t i = 0; i < 16; ++i) {
        frame.transform[i] = r.f32();
    }
    for (size_t i = 0; i < 3; ++i) {
        frame.velocity[i] = r.f32();
    }
    for (size_t i = 0; i < 3; ++i) {
        frame.rotation_axis[i] = r.f32();
    }
    frame.rotation_angle = r.f32();

    const uint16_t mcount = r.u16();
    frame.meshes.reserve(plausible(mcount, r, 11));
    for (uint16_t i = 0; i < mcount; ++i) {
        frame.meshes.push_back(read_mesh(r));
    }

    const uint16_t lcount = r.u16();
    frame.lights.reserve(plausible(lcount, r, 28));
    for (uint16_t i = 0; i < lcount; ++i) {
        Light light;
        light.type = r.u16();
        const uint8_t* pad = r.take(2);
        light.padding = {pad[0], pad[1]};
        light.colour = r.u32();
        light.constant = r.f32();
        light.linear = r.f32();
        light.quadratic = r.f32();
        light.penumbra = r.f32();
        light.umbra = r.f32();
        frame.lights.push_back(light);
    }

    const uint16_t ccount = r.u16();
    frame.children.reserve(plausible(ccount, r, 99));
    for (uint16_t i = 0; i < ccount; ++i) {
        frame.children.push_back(read_frame(r, depth + 1));
    }
    return frame;
}

void write_frame(BinaryWriter& w, const Frame& frame) {
    w.str8(frame.name, "frame name");
    for (const auto& m : frame.transform) {
        w.f32(m);
    }
    for (const auto& v : frame.velocity) {
        w.f32(v);
    }
    for (const auto& a : frame.rotation_axis) {
        w.f32(a);
    }
    w.f32(frame.rotation_angle);

    check_count(frame.meshes.size(), "meshes in one frame");
    w.u16(static_cast<uint16_t>(frame.meshes.size()));
    for (const auto& mesh : frame.meshes) {
        write_mesh(w, mesh);
    }

    check_count(frame.lights.size(), "lights in one frame");
    w.u16(static_cast<uint16_t>(frame.lights.size()));
    for (const auto& light : frame.lights) {
        w.u16(light.type);
        w.bytes(light.padding.data(), 2);
        w.u32(light.colour);
        w.f32(light.constant);
        w.f32(light.linear);
        w.f32(light.quadratic);
        w.f32(light.penumbra);
        w.f32(light.umbra);
    }

    check_count(frame.children.size(), "child frames");
    w.u16(static_cast<uint16_t>(frame.children.size()));
    for (const auto& child : frame.children) {
        write_frame(w, child);
    }
}

void walk_const_impl(const Frame& frame, int depth,
                     const std::function<void(const Frame&, int)>& fn) {
    fn(frame, depth);
    for (const auto& child : frame.children) {
        walk_const_impl(child, depth + 1, fn);
    }
}

void walk_mut_impl(Frame& frame, int depth,
                   const std::function<void(Frame&, int)>& fn) {
    fn(frame, depth);
    for (auto& child : frame.children) {
        walk_mut_impl(child, depth + 1, fn);
    }
}

} // namespace

void World::walk(const std::function<void(const Frame&, int)>& fn) const {
    walk_const_impl(root, 0, fn);
}

void World::walk_mut(const std::function<void(Frame&, int)>& fn) {
    walk_mut_impl(root, 0, fn);
}

const Frame* World::find(const std::string& name) const {
    const std::string target = ascii_lower(name);
    const Frame* result = nullptr;
    walk([&](const Frame& frame, int) {
        if (!result && ascii_lower(frame.name) == target) {
            result = &frame;
        }
    });
    return result;
}

Frame* World::find(const std::string& name) {
    const std::string target = ascii_lower(name);
    Frame* result = nullptr;
    walk_mut([&](Frame& frame, int) {
        if (!result && ascii_lower(frame.name) == target) {
            result = &frame;
        }
    });
    return result;
}

std::vector<std::string> World::textures() const {
    std::set<std::string> names;
    walk([&](const Frame& frame, int) {
        for (const auto& mesh : frame.meshes) {
            for (const auto& surface : mesh.surfaces) {
                if (!surface.texture.empty()) {
                    names.insert(ascii_lower(surface.texture));
                }
            }
        }
    });
    return std::vector<std::string>(names.begin(), names.end());
}

std::vector<std::string> World::problems() const {
    std::vector<std::string> found;
    walk([&](const Frame& frame, int) {
        const std::string where =
            frame.name.empty() ? "the root frame" : ("frame '" + frame.name + "'");
        for (size_t i = 0; i < frame.meshes.size(); ++i) {
            for (const auto& p : mesh_problems(frame.meshes[i], false)) {
                found.push_back(where + ", mesh " + std::to_string(i) + ": " + p);
            }
        }
    });
    return found;
}

std::vector<uint8_t> World::to_bytes() const {
    BinaryWriter w;
    w.bytes(reinterpret_cast<const uint8_t*>(kStamp), 4);
    w.u32(version);
    w.u32(background);
    check_count(walls.size(), "walls");
    w.u16(static_cast<uint16_t>(walls.size()));
    for (const auto& wall : walls) {
        w.f64(wall.x1);
        w.f64(wall.z1);
        w.f64(wall.x2);
        w.f64(wall.z2);
    }
    w.f64(top);
    w.f64(bottom);
    write_frame(w, root);
    return w.take();
}

void World::save(const std::string& path) const {
    write_file_bytes(path, to_bytes());
}

World read(const uint8_t* data, size_t size) {
    BinaryReader r(data, size, "world.wdb");
    const uint8_t* stamp = r.take(4);
    if (std::memcmp(stamp, kStamp, 4) != 0) {
        throw FormatError("not a V-Chat world: no WDBV stamp");
    }
    const uint32_t version = r.u32();
    if (version != kVersion) {
        throw FormatError("version " + std::to_string(version) +
                          "; V-Chat 2.0 reads only version " + std::to_string(kVersion));
    }
    World world;
    world.version = version;
    world.background = r.u32();
    const uint16_t wcount = r.u16();
    world.walls.resize(wcount);
    for (uint16_t i = 0; i < wcount; ++i) {
        world.walls[i].x1 = r.f64();
        world.walls[i].z1 = r.f64();
        world.walls[i].x2 = r.f64();
        world.walls[i].z2 = r.f64();
    }
    world.top = r.f64();
    world.bottom = r.f64();
    world.root = read_frame(r);
    if (r.remaining() != 0) {
        throw FormatError(std::to_string(r.remaining()) +
                          " bytes left over after the root frame");
    }
    return world;
}

World read(const std::vector<uint8_t>& data) {
    return read(data.data(), data.size());
}

World load(const std::string& path) {
    return read(read_file_bytes(path));
}

} // namespace vchat::wdb
