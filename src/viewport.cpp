#include "viewport.hpp"

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <bit>
#include <bitset>
#include <fstream>
#include <map>
#include <stdexcept>

namespace wol::studio {
namespace {
constexpr int shadowSize = 1024;
struct Brick {
    glm::ivec4 base;
    uint32_t cell[512]{};
    int adjacent[28]{};
};
struct Material { glm::vec4 base, properties; };
static_assert(sizeof(Brick) == 2176);

GLuint program(const std::filesystem::path& root, std::initializer_list<const char*> files) {
    GLuint id = glCreateProgram();
    for (auto file : files) {
        auto path = root / file;
        std::ifstream f(path);
        if (!f) throw std::runtime_error("Cannot open shader " + path.string());
        std::string source{std::istreambuf_iterator<char>(f), {}};
        const char* src = source.c_str();
        auto type = path.extension() == ".comp" ? GL_COMPUTE_SHADER :
                    path.extension() == ".vert" ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER;
        GLuint shader = glCreateShader(type);
        glShaderSource(shader,1,&src,nullptr);
        glCompileShader(shader);
        GLint ok;
        glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if (!ok) {
            char log[4096]{};
            glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
            throw std::runtime_error(std::string(file)+"\n"+log);
        }
        glAttachShader(id,shader);
        glDeleteShader(shader);
    }
    glLinkProgram(id);
    GLint ok;
    glGetProgramiv(id,GL_LINK_STATUS,&ok);
    if (!ok) {
        char log[4096]{};
        glGetProgramInfoLog(id,sizeof(log),nullptr,log);
        throw std::runtime_error(log);
    }
    return id;
}

void matrix(GLuint id, const char* name, const glm::mat4& value) {
    glProgramUniformMatrix4fv(id,glGetUniformLocation(id,name),1,GL_FALSE,glm::value_ptr(value));
}

class Viewport final : public WorkstationViewport {
    std::filesystem::path shaders;
    GLuint vao{}, compute{}, sky{}, depth{}, surface{}, fbo{}, shadow{};
    GLuint buffers[4]{}, wire{};
    GLuint emission{}, bloom{}, glowFbo{}, glow{}, glowDepth{};
    std::bitset<256> emitters, visibleMaterials;
    std::vector<Vec3i> visibleCells;
    std::vector<Vec3i> targets;
    bool subtract{};
    int width = 1, height = 1;
    float cellSize=kBaseVoxelSizeMeters;
    float bodyHeight = 1.75f, frameHeight = 1.75f;
    StudioViewportState state;
    CameraOrbitState orbit;
    glm::vec3 eye{}, light = glm::normalize(glm::vec3(.65f,.92f,.80f));
    glm::mat4 view{}, projection{};

    void updateCamera() {
        float pitch = glm::radians(orbit.pitch_deg), yaw = glm::radians(orbit.yaw_deg);
        auto t = orbit.target_m;
        glm::vec3 target{t.x,t.y,t.z};
        eye = target + orbit.distance_m * glm::vec3(sin(yaw)*cos(pitch),sin(pitch),cos(yaw)*cos(pitch));
        view = glm::lookAt(eye,target,{0,1,0});
        projection = glm::perspective(glm::radians(28.f),float(width)/height,.002f,frameHeight*20.f);
    }

    void draw(GLuint id, const glm::mat4& transform) {
        glUseProgram(id);
        matrix(id,"viewProj",transform);
        glProgramUniform1f(id,glGetUniformLocation(id,"voxelSize"),frameHeight/70);
        glProgramUniform1f(id,glGetUniformLocation(id,"characterSize"),cellSize);
        glBindVertexArray(vao);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,buffers[1]);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,3,buffers[3]);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER,buffers[2]);
        glDrawArraysIndirect(GL_TRIANGLES,nullptr);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER,0);
    }

    void releaseGlow() {
        glDeleteFramebuffers(1,&glowFbo);
        glDeleteTextures(1,&glow);
        glDeleteTextures(1,&glowDepth);
        glowFbo=glow=glowDepth=0;
    }

    void drawBloom() {
        const int w=(width+1)/2, h=(height+1)/2;
        if (!glowFbo) {
            glCreateTextures(GL_TEXTURE_2D,1,&glow);
            int levels=std::bit_width(unsigned(std::max(w,h)));
            glTextureStorage2D(glow,levels,GL_R11F_G11F_B10F,w,h);
            glTextureParameteri(glow,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTextureParameteri(glow,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTextureParameteri(glow,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
            glCreateTextures(GL_TEXTURE_2D,1,&glowDepth);
            glTextureStorage2D(glowDepth,1,GL_DEPTH_COMPONENT24,w,h);
            glCreateFramebuffers(1,&glowFbo);
            glNamedFramebufferTexture(glowFbo,GL_COLOR_ATTACHMENT0,glow,0);
            glNamedFramebufferTexture(glowFbo,GL_DEPTH_ATTACHMENT,glowDepth,0);
            if (glCheckNamedFramebufferStatus(glowFbo,GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Bloom framebuffer unavailable.");
        }
        glBindFramebuffer(GL_FRAMEBUFFER,glowFbo);
        glViewport(0,0,w,h);
        constexpr GLfloat black[4]{};
        glClearBufferfv(GL_COLOR,0,black);
        glClear(GL_DEPTH_BUFFER_BIT);
        glProgramUniform3fv(emission,glGetUniformLocation(emission,"eye"),1,glm::value_ptr(eye));
        draw(emission,projection*view);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glGenerateTextureMipmap(glow);

        glViewport(0,0,width,height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_COLOR);
        glBindTextureUnit(1,glow);
        glUseProgram(bloom);
        glUniform2f(glGetUniformLocation(bloom,"resolution"),float(width),float(height));
        glDrawArrays(GL_TRIANGLES,0,3);
        glBindTextureUnit(1,0);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
    }

public:
    explicit Viewport(std::filesystem::path root) : shaders(std::move(root)) {}
    bool Initialize(uint32_t w, uint32_t h) override {
        Resize(w,h);
        glCreateVertexArrays(1,&vao);
        wire = program(shaders,{"wire.vert","wire.frag"});
        compute = program(shaders,{"mesh.comp"});
        sky = program(shaders,{"sky.vert","sky.frag"});
        surface = program(shaders,{"surface.vert","surface.frag"});
        depth = program(shaders,{"surface.vert","depth.frag"});
        emission = program(shaders,{"surface.vert","emission.frag"});
        bloom = program(shaders,{"sky.vert","bloom.frag"});

        glCreateTextures(GL_TEXTURE_2D,1,&shadow);
        glTextureStorage2D(shadow,1,GL_DEPTH_COMPONENT24,shadowSize,shadowSize);
        glTextureParameteri(shadow,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
        glTextureParameteri(shadow,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTextureParameteri(shadow,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTextureParameteri(shadow,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTextureParameteri(shadow,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glCreateFramebuffers(1,&fbo);
        glNamedFramebufferTexture(fbo,GL_DEPTH_ATTACHMENT,shadow,0);
        glNamedFramebufferDrawBuffer(fbo,GL_NONE);
        glNamedFramebufferReadBuffer(fbo,GL_NONE);
        return glCheckNamedFramebufferStatus(fbo,GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    void Resize(uint32_t w, uint32_t h) override {
        releaseGlow();
        width = std::max(1u,w);
        height = std::max(1u,h);
        updateCamera();
    }
    void SetCamera(const CameraOrbitState& c) override { orbit = c; updateCamera(); }
    void SetViewportState(const StudioViewportState& s) override {
        bool changed = s.environment != state.environment;
        state = s;
        if (changed) updateShadow();
    }

    void UpdateMaterial(const VoxelMaterialDef& m) override {
        emitters.set(m.id,m.emissive>0);
        auto rgb = m.albedo_rgb;
        Material entry{{rgb[0],rgb[1],rgb[2],m.color_jitter},
                       {m.roughness,m.metallic,m.emissive,m.translucency}};
        glNamedBufferSubData(buffers[3],m.id*sizeof(entry),sizeof(entry),&entry);
    }

    std::optional<CellHit> PickCell(float u,float v) const override {
        auto ray = glm::inverse(projection*view)*glm::vec4(2*u-1,1-2*v,0,1);
        auto direction = glm::normalize(glm::vec3(ray)/ray.w-eye);
        for (int axis=0;axis<3;++axis)
            if (std::abs(direction[axis])<1e-8f) direction[axis]=1e-8f;
        auto inv = 1.f/direction;
        auto origin = eye/cellSize;
        float best = 1e10f;
        std::optional<CellHit> hit;
        for (auto pos:visibleCells) {
            auto a=(glm::vec3(pos.x,pos.y,pos.z)-origin)*inv;
            auto lo=glm::min(a,a+inv), hi=glm::max(a,a+inv);
            float t=std::max({lo.x,lo.y,lo.z});
            if (t<0 || t>=best || t>std::min({hi.x,hi.y,hi.z})) continue;
            best=t;
            auto adjacent=pos;
            if (t==lo.x) adjacent.x+=direction.x<0 ? 1 : -1;
            else if (t==lo.y) adjacent.y+=direction.y<0 ? 1 : -1;
            else adjacent.z+=direction.z<0 ? 1 : -1;
            hit=CellHit{pos,adjacent};
        }
        return hit;
    }
    void SetBrushPreview(const SculptBrushState& brush, const std::vector<Vec3i>& cells) override {
        if (cells.size()>54) throw std::runtime_error("Brush exceeds preview capacity.");
        targets=cells;
        subtract=brush.active_tool==SculptTool::SubtractChisel || brush.active_tool==SculptTool::Erase ||
                 brush.active_tool==SculptTool::SmoothErode;
    }
    float FramingHeight() const override { return frameHeight; }
    Ruler Measure() const override {
        auto project = [&](float y) {
            auto p = projection * view * glm::vec4(0,y,0,1);
            return (1.f - p.y / std::max(.001f,p.w)) * height * .5f;
        };
        float top = project(bodyHeight), bottom = project(0);
        return {.5f*width - .39f*std::abs(bottom-top),top,bottom};
    }

    void UploadProjectVoxels(const StudioProject& p, LodTier tier) override {
        std::array<Material,256> lut{};
        emitters.reset();
        for (auto& m : p.material_lut) {
            emitters.set(m.id,m.emissive>0);
            auto rgb = m.albedo_rgb;
            lut[m.id] = {{rgb[0],rgb[1],rgb[2],m.color_jitter},
                         {m.roughness,m.metallic,m.emissive,m.translucency}};
        }
        auto preview=BuildLodPreview(p,tier);
        cellSize=preview.meters_per_voxel;
        bodyHeight=p.height_voxels*p.voxelMeters();
        frameHeight=preview.framing_height_m;
        std::map<Vec3i, int> index;
        std::vector<Brick> bricks;
        size_t occupied = 0;
        auto write = [&](int x, int y, int z, uint32_t material) {
            Vec3i c{x>>3,y>>3,z>>3};
            auto [it,added] = index.emplace(c,int(bricks.size()));
            if (added) {
                auto& b = bricks.emplace_back();
                b.base = {8*c.x,8*c.y,8*c.z,0};
            }
            auto& dst = bricks[it->second].cell[(x&7) + (y&7)*8 + (z&7)*64];
            if (!dst) ++occupied;
            dst = material;
        };
        visibleCells.clear();
        visibleMaterials.reset();
        for (auto [pos,value]:preview.cells) {
            visibleMaterials.set(value.material_id);
            if (tier==LodTier::Lod0_2_5cm && EquipmentFit::pickable(p,value.material_id))
                visibleCells.push_back(pos);
            write(pos.x,pos.y,pos.z,std::bit_cast<uint32_t>(value)&0x7fffffffu);
        }
        // Stepped, three-course turntable. Its display scale follows framing.
        for (int y=-3; y<0; ++y)
            for (int x=-27; x<27; ++x)
                for (int z=-27; z<27; ++z) {
                    float r = std::hypot(x+.5f,z+.5f);
                    if (r < (y == -2 ? 26.5f : 27.f)) write(x,y,z,0x80000000u);
                }

        for (auto [c,i] : index) {
            for (int j=0; j<27; ++j) {
                auto it = index.find({c.x+j%3-1,c.y+j/3%3-1,c.z+j/9-1});
                bricks[i].adjacent[j] = it == index.end() ? -1 : it->second;
            }
        }
        // Face records have 16-byte std430 alignment. The instance counter
        // doubles as the indirect draw command, so no GPU readback is needed.
        glDeleteBuffers(4,buffers);
        glCreateBuffers(4,buffers);
        uint32_t indirect[]{6,0,0,0};
        glNamedBufferStorage(buffers[0],bricks.size()*sizeof(Brick),bricks.data(),0);
        glNamedBufferStorage(buffers[1],occupied*6*32,nullptr,0);
        glNamedBufferStorage(buffers[2],sizeof(indirect),indirect,0);
        glNamedBufferStorage(buffers[3],sizeof(lut),lut.data(),GL_DYNAMIC_STORAGE_BIT);
        for (int i = 0; i < 4; ++i) glBindBufferBase(GL_SHADER_STORAGE_BUFFER,i,buffers[i]);
        glUseProgram(compute);
        glDispatchCompute(GLuint(bricks.size()),1,1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);

        updateShadow();
    }

    void updateShadow() {
        static const glm::vec3 keys[] = {{.65f,.92f,.80f},{-.55f,1.f,.65f},{.9f,.32f,.54f},
                                         {-.25f,1.f,.32f},{-.84f,.35f,.66f}};
        light=glm::normalize(keys[int(state.environment)]);
        glm::vec3 center(0,bodyHeight*.45f,0);
        float r = frameHeight*.85f;
        glm::mat4 lightProj = glm::ortho(-r,r,-r,r,.01f,6*r) *
                              glm::lookAt(center+light*(3*r),center,glm::vec3(0,1,0));
        matrix(surface,"lightProj",lightProj);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glViewport(0,0,shadowSize,shadowSize);
        glEnable(GL_DEPTH_TEST);
        glClear(GL_DEPTH_BUFFER_BIT);
        draw(depth,lightProj);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
    }

    void RenderFrame(float) override {
        glViewport(0,0,width,height);
        glClear(GL_DEPTH_BUFFER_BIT);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glBindVertexArray(vao);
        glUseProgram(sky);
        glUniform1i(glGetUniformLocation(sky,"environment"),int(state.environment));
        glProgramUniform1i(surface,glGetUniformLocation(surface,"environment"),int(state.environment));
        glUniform2f(glGetUniformLocation(sky,"resolution"),float(width),float(height));
        auto rotation = glm::transpose(glm::mat3(view));
        glUniformMatrix3fv(glGetUniformLocation(sky,"camera"),1,GL_FALSE,glm::value_ptr(rotation));
        glDrawArrays(GL_TRIANGLES,0,3);
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glBindTextureUnit(0,shadow);
        glProgramUniform3fv(surface,glGetUniformLocation(surface,"eye"),1,glm::value_ptr(eye));
        glProgramUniform3fv(surface,glGetUniformLocation(surface,"key"),1,glm::value_ptr(light));
        glProgramUniform1i(surface,glGetUniformLocation(surface,"edges"),state.show_voxel_edges);
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        draw(surface,projection*view);
        glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        if (state.bloom && (emitters & visibleMaterials).any()) drawBloom();
        if (!targets.empty()) {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glUseProgram(wire);
            matrix(wire,"viewProj",projection*view);
            glUniform1f(glGetUniformLocation(wire,"characterSize"),cellSize);
            glUniform1i(glGetUniformLocation(wire,"cellCount"),int(targets.size()));
            std::array<GLfloat,54*3> coords{};
            size_t i=0;
            for (auto c:targets) {
                coords[i++]=float(c.x);
                coords[i++]=float(c.y);
                coords[i++]=float(c.z);
            }
            glUniform3fv(glGetUniformLocation(wire,"cells[0]"),GLsizei(targets.size()),coords.data());
            glUniform2f(glGetUniformLocation(wire,"screen"),float(width),float(height));
            glUniform1i(glGetUniformLocation(wire,"subtracting"),subtract);
            glDrawArraysInstanced(GL_TRIANGLES,0,72,GLsizei(2*targets.size()));
        }
        glBindTextureUnit(0,0);
        glBindVertexArray(0);
        glUseProgram(0);
    }

    void Shutdown() override {
        releaseGlow();
        glDeleteFramebuffers(1,&fbo);
        glDeleteTextures(1,&shadow);
        glDeleteBuffers(4,buffers);
        glDeleteVertexArrays(1,&vao);
        for (auto id : {surface,sky,depth,compute,wire,emission,bloom}) glDeleteProgram(id);
    }
};
} // namespace
std::unique_ptr<WorkstationViewport> makeViewport(std::filesystem::path shaders) {
    return std::make_unique<Viewport>(std::move(shaders));
}
} // namespace wol::studio
