#include "viewport.hpp"

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <bit>
#include <bitset>
#include <fstream>
#include <unordered_map>
#include <numeric>
#include <stdexcept>

namespace wol::studio {
namespace {
constexpr int shadowSize = 1024;
struct BrickHash {
    size_t operator()(Vec3i c) const noexcept {
        return uint32_t(c.x)*73856093u ^ uint32_t(c.y)*19349663u ^ uint32_t(c.z)*83492791u;
    }
};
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
    // Keep original ordinals for equal-distance face and edge hits.
    struct Node {
        glm::vec3 low,high;
        size_t begin,end,left{},right{};
    };
    std::vector<Node> nodes;
    std::vector<size_t> order;
    size_t partitionCells(size_t first,size_t last) {
        size_t id=nodes.size();
        auto point=[&](size_t i) {
            auto p=visibleCells[i];
            return glm::vec3(p.x,p.y,p.z);
        };
        auto low=point(order[first]),high=low;
        for (size_t i=first+1;i<last;++i) {
            auto p=point(order[i]);
            low=glm::min(low,p);
            high=glm::max(high,p);
        }
        nodes.push_back({low,high+1.f,first,last});
        if (last-first>16) {
            auto extent=high-low;
            int axis=extent.x>extent.y ? 0 : 1;
            if (extent.z>extent[axis]) axis=2;
            auto middle=(first+last)/2;
            std::nth_element(order.begin()+first,order.begin()+middle,order.begin()+last,
                [&](size_t a,size_t b){return point(a)[axis]<point(b)[axis];});
            nodes[id].left=partitionCells(first,middle);
            nodes[id].right=partitionCells(middle,last);
        }
        return id;
    }
    std::vector<Vec3i> targets, rejected;
    bool subtract{};
    int width = 1, height = 1;
    std::array<std::optional<CellVolume>,kStandardRigJointCount> boneBounds;
    struct PoseDisplay {
        std::vector<Vec3i> joints,sockets;
        std::array<glm::vec4,4> contacts{}; // XZ center and half extents in floor units
        std::array<glm::vec4,kStandardRigJointCount> rigid{};
    };
    PoseDisplay primary,combat;
    const PoseDisplay& display() const {
        return posed && state.pose==ViewportPose::Combat ? combat : primary;
    }
    float nativeSize{};
    bool piece{},posed{};
    float cellSize=kBaseVoxelSizeMeters;
    float bodyHeight = 1.75f, frameHeight = 1.75f;
    StudioViewportState state;
    CameraOrbitState orbit;
    glm::vec3 eye{}, light = glm::normalize(glm::vec3(.65f,.92f,.80f));
    glm::mat4 view{}, projection{};

    static constexpr float halfFov=glm::radians(14.f);
    static glm::mat3 basis(const CameraOrbitState& c) {
        float pitch=glm::radians(c.pitch_deg), yaw=glm::radians(c.yaw_deg);
        auto snap=[](float x){return std::abs(x)<1e-6f ? 0.f : x;};
        glm::vec3 right(snap(std::cos(yaw)),0,-snap(std::sin(yaw)));
        glm::vec3 back(-right.z*snap(std::cos(pitch)),std::sin(pitch),right.x*snap(std::cos(pitch)));
        return {right,glm::cross(back,right),back};
    }
    void Pan(CameraOrbitState& c,float dx,float dy,int windowHeight) const override {
        auto delta=basis(c)*glm::vec3(-dx,dy,0)*(2*c.distance_m*std::tan(halfFov)/std::max(1,windowHeight));
        c.target_m.x+=delta.x;
        c.target_m.y+=delta.y;
        c.target_m.z+=delta.z;
    }
    void updateCamera() {
        auto t = orbit.target_m;
        glm::vec3 target{t.x,t.y,t.z};
        auto axes=basis(orbit);
        // Orthographic zoom changes the window, never the near plane.
        eye=target+axes[2]*(orbit.orthographic ? frameHeight*8 : orbit.distance_m);
        view=glm::mat4(glm::transpose(axes))*glm::translate(glm::mat4(1.f),-eye);
        float aspect=float(width)/height, h=orbit.distance_m*std::tan(halfFov);
        projection=orbit.orthographic ? glm::ortho(-h*aspect,h*aspect,-h,h,.002f,frameHeight*20.f)
                                      : glm::perspective(2*halfFov,aspect,.002f,frameHeight*20.f);
    }

    void draw(GLuint id, const glm::mat4& transform) {
        glUseProgram(id);
        glProgramUniform1i(id,glGetUniformLocation(id,"softStudio"),state.backdrop==StudioBackdrop::Soft);
        matrix(id,"viewProj",transform);
        glProgramUniform1i(id,glGetUniformLocation(id,"posed"),posed);
        if (posed) glProgramUniform4fv(id,glGetUniformLocation(id,"rigid[0]"),GLsizei(display().rigid.size()),glm::value_ptr(display().rigid[0]));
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
        glUniform1f(glGetUniformLocation(bloom,"intensity"),state.backdrop!=StudioBackdrop::Environment ? .26f : 1.f);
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
        bool changed = (posed && s.pose!=state.pose) || s.environment != state.environment ||
                       s.backdrop != state.backdrop ||
                       s.lightYawDegrees != state.lightYawDegrees || s.lightLift != state.lightLift;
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

    std::optional<CellHit> PickCell(float u,float v,bool reference=false) const override {
        auto axes=glm::transpose(glm::mat3(view));
        auto offset=axes*glm::vec3((2*u-1)/projection[0][0],(1-2*v)/projection[1][1],0);
        auto direction=orbit.orthographic ? -axes[2] : glm::normalize(offset-axes[2]);
        glm::vec3 inv{};
        for (int i=0;i<3;++i) if (direction[i]!=0) inv[i]=1.f/direction[i];
        auto origin = (orbit.orthographic ? eye+offset : eye)/cellSize;
        float depthScale=cellSize*glm::dot(direction,-axes[2]);
        float nearT=.002f/depthScale, best=frameHeight*20.f/depthScale;
        // Parallel rays belong to exactly one half-open slab at a shared boundary.
        auto slabs=[&](glm::vec3 low,glm::vec3 high,glm::vec3& lo,glm::vec3& hi) {
            auto a=(low-origin)*inv,b=(high-origin)*inv;
            lo=glm::min(a,b);
            hi=glm::max(a,b);
            for (int i=0;i<3;++i) if (direction[i]==0) {
                if (origin[i]<low[i] || origin[i]>=high[i]) return false;
                lo[i]=-1.f;
                hi[i]=best;
            }
            return true;
        };
        std::optional<CellHit> hit;
        size_t winner=visibleCells.size();
        auto test=[&](size_t index) {
            auto pos=visibleCells[index];
            glm::vec3 low(pos.x,pos.y,pos.z),lo,hi;
            if (!slabs(low,low+1.f,lo,hi)) return;
            float t=std::max({lo.x,lo.y,lo.z});
            if (t<nearT || t>best || (t==best && index>=winner) || t>std::min({hi.x,hi.y,hi.z})) return;
            winner=index;
            best=t;
            auto adjacent=pos;
            if (t==lo.x) adjacent.x+=direction.x<0 ? 1 : -1;
            else if (t==lo.y) adjacent.y+=direction.y<0 ? 1 : -1;
            else adjacent.z+=direction.z<0 ? 1 : -1;
            hit=CellHit{pos,adjacent};
        };
        auto visit=[&](auto&& self,size_t id)->void {
            const auto& node=nodes[id];
            // Conservative padding includes grazing hits despite slab rounding.
            glm::vec3 lo,hi;
            if (!slabs(node.low-.01f,node.high+.01f,lo,hi)) return;
            if (std::max({0.f,lo.x,lo.y,lo.z})>std::min({best,hi.x,hi.y,hi.z})) return;
            if (node.left) {
                self(self,node.left);
                self(self,node.right);
            } else for (size_t i=node.begin;i<node.end;++i) test(order[i]);
        };
        if (reference) {
            for (size_t i=0;i<visibleCells.size();++i) test(i);
        } else if (!nodes.empty()) visit(visit,0);
        return hit;
    }
    std::span<const Vec3i> PickableCells() const override { return visibleCells; }
    bool Visible(CellHit face) const override {
        auto [cell,out]=face;
        glm::vec3 center=glm::vec3(cell.x,cell.y,cell.z)+.5f;
        glm::vec3 normal(out.x-cell.x,out.y-cell.y,out.z-cell.z);
        auto clip=projection*view*glm::vec4((center+.499f*normal)*cellSize,1);
        if (clip.w<=0 || std::abs(clip.x)>clip.w || std::abs(clip.y)>clip.w) return false;
        auto hit=PickCell(.5f+.5f*clip.x/clip.w,.5f-.5f*clip.y/clip.w);
        return hit && *hit==face;
    }
    float SampleStep() const override {
        return std::clamp(.2f*height*projection[1][1]*cellSize/(orbit.orthographic ? 1.f : orbit.distance_m),.125f,1.f);
    }
    void SetBrushPreview(const SculptBrushState& brush, const std::vector<Vec3i>& cells,
                         const std::set<Vec3i>& denied) override {
        rejected.assign(denied.begin(),denied.end());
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

    void UploadProjectVoxels(const StudioProject& p, LodTier tier,ViewportPose stance) override {
        std::array<Material,256> lut{};
        emitters.reset();
        for (auto& m : p.material_lut) {
            emitters.set(m.id,m.emissive>0);
            auto rgb = m.albedo_rgb;
            lut[m.id] = {{rgb[0],rgb[1],rgb[2],m.color_jitter},
                         {m.roughness,m.metallic,m.emissive,m.translucency}};
        }
        piece=p.isPiece();
        posed=p.grid==GridProfile::Hero && !piece && (stance==ViewportPose::Walk || stance==ViewportPose::Combat);
        auto geometry=posed ? BuildArticulatedLod(p,tier) : ArticulatedLod{BuildLodPreview(p,tier),{}};
        auto& preview=geometry.shell;
        cellSize=preview.meters_per_voxel;
        nativeSize=p.voxelMeters();
        boneBounds={};
        state.pose=stance;
        // Walk and Combat share the same capped geometry. Cache both sets
        // of grounded transforms and markers until the next voxel upload.
        // Each flat foot and toe can land independently. Keep only the
        // lowest occupied slice of each binding, including fitted boots.
        constexpr uint8_t soles[]={17,18,21,22};
        std::array<std::optional<CellVolume>,4> footprints{};
        auto prepare=[&](PoseDisplay& out,const HeroPose& pose) {
            out.joints.clear();
            out.sockets.clear();
            auto marker=[&](uint8_t i,Vec3i offset) {
                auto [x,y,z]=RigPivot(i,p.height_voxels);
                if (!posed) return Vec3i{x+offset.x,y+offset.y,z+offset.z};
                auto point=pose[i].Apply({float(x+offset.x),float(y+offset.y),float(z+offset.z)});
                return Vec3i{int(std::round(point.x)),int(std::round(point.y)),int(std::round(point.z))};
            };
            for (uint8_t i=0;i<kStandardRigJointCount;++i) {
                out.joints.push_back(marker(i,{}));
                auto& t=pose[i];
                out.rigid[i]={t.cosine,t.sine,t.translation.y*nativeSize,t.translation.z*nativeSize};
            }
            out.contacts={};
            for (size_t i=0;i<footprints.size();++i) {
                if (!footprints[i]) continue;
                auto [a,b]=*footprints[i];
                auto t=out.rigid[soles[i]];
                if (std::abs(a.y*cellSize+t.z)>.001f*cellSize) continue;
                out.contacts[i]=glm::vec4((a.x+b.x)*.5f*cellSize,(a.z+b.z)*.5f*cellSize+t.w,
                                         (b.x-a.x)*.5f*cellSize,(b.z-a.z)*.5f*cellSize)*(70.f/frameHeight);
            }
            for (auto& s:p.sockets) if (s.parent_bone_id<out.joints.size()) {
                out.sockets.push_back(marker(s.parent_bone_id,s.local_voxel_offset));
            }
        };
        bodyHeight=p.height_voxels*p.voxelMeters();
        frameHeight=preview.framing_height_m;
        std::unordered_map<Vec3i, int, BrickHash> index;
        std::vector<Brick> bricks;
        size_t occupied = 0;
        auto write = [&](int x, int y, int z, uint32_t material) {
            Vec3i c{x>>3,y>>3,z>>3};
            auto [it,added] = index.try_emplace(c,int(bricks.size()));
            if (added) {
                auto& b = bricks.emplace_back();
                b.base = {8*c.x,8*c.y,8*c.z,0};
            }
            auto& dst = bricks[it->second].cell[(x&7) + (y&7)*8 + (z&7)*64];
            if (!dst) ++occupied;
            dst = material;
        };
        std::vector<Vec3i> pickable;
        if (tier==LodTier::Lod0_2_5cm) pickable.reserve(visibleCells.size());
        visibleMaterials.reset();
        // Both inspected poses keep feet flat. Collect each binding's lowest
        // cell during upload so grounding doesn't rescan the entire grid twice.
        std::array<std::optional<Vec3i>,kStandardRigJointCount> lowest{};
        for (auto [pos,value]:preview.cells) {
            if (posed && value.bone_id<lowest.size()) {
                auto& bottom=lowest[value.bone_id];
                if (!bottom || pos.y<bottom->y) bottom=pos;
            }
            auto sole=std::ranges::find(soles,value.bone_id);
            if (!piece && sole!=std::end(soles)) {
                auto& foot=footprints[sole-soles];
                if (!foot || pos.y<foot->low.y) foot=CellVolume{pos,{pos.x+1,pos.y+1,pos.z+1}};
                if (pos.y==foot->low.y) {
                    auto& [a,b]=*foot;
                    a.x=std::min(a.x,pos.x); a.z=std::min(a.z,pos.z);
                    b.x=std::max(b.x,pos.x+1); b.z=std::max(b.z,pos.z+1);
                }
            }
            visibleMaterials.set(value.material_id);
            if (EquipmentFit::pickable(p,value.material_id) && value.bone_id<boneBounds.size()) {
                auto& box=boneBounds[value.bone_id];
                if (!box) box=CellVolume{pos,pos};
                auto& [a,b]=*box;
                a={std::min(a.x,pos.x),std::min(a.y,pos.y),std::min(a.z,pos.z)};
                b={std::max(b.x,pos.x+1),std::max(b.y,pos.y+1),std::max(b.z,pos.z+1)};
            }
            if (tier==LodTier::Lod0_2_5cm && EquipmentFit::pickable(p,value.material_id))
                pickable.push_back(pos);
            // Reserve two GPU-only flags for the turntable and selection tint.
            bool selected=tier==LodTier::Lod0_2_5cm && p.selection.contains(pos) && EquipmentFit::pickable(p,value.material_id);
            write(pos.x,pos.y,pos.z,(std::bit_cast<uint32_t>(value)&0x3fffffffu)|(selected ? 0x40000000u : 0u));
        }
        // Paint and selection often leave the pick tree unchanged. Compare the
        // full ordered positions so equal-depth hits retain their tie breaks.
        if (pickable!=visibleCells) {
            visibleCells=std::move(pickable);
            nodes.clear();
            order.resize(visibleCells.size());
            std::iota(order.begin(),order.end(),size_t{});
            if (!order.empty()) partitionCells(0,order.size());
        }
        LodPreview support{cellSize,frameHeight,{}};
        if (posed) for (uint8_t i=0;i<lowest.size();++i)
            if (lowest[i]) support.cells.emplace(*lowest[i],preview.cells.at(*lowest[i]));
        prepare(primary,posed ? InspectHeroPose(support,ViewportPose::Walk) : HeroPose{});
        if (posed) prepare(combat,InspectHeroPose(support,ViewportPose::Combat));
        // Stepped, three-course turntable. Its display scale follows framing.
        for (int y=-3; y<0; ++y)
            for (int x=-27; x<27; ++x)
                for (int z=-27; z<27; ++z) {
                    float r = std::hypot(x+.5f,z+.5f);
                    if (r < (y == -2 ? 26.5f : 27.f)) write(x,y,z,0x80000000u);
                }

        auto linkBricks=[&] {
            for (auto [c,i] : index) {
                for (int j=0; j<27; ++j) {
                    auto it = index.find({c.x+j%3-1,c.y+j/3%3-1,c.z+j/9-1});
                    bricks[i].adjacent[j] = it == index.end() ? -1 : it->second;
                }
            }
        };
        linkBricks();
        // Keep interlocking end caps separate from the authored lattice.
        // Each batch needs independent neighbor links for face culling.
        if (!geometry.joints.empty()) {
            index.clear();
            for (auto [pos,value]:geometry.joints)
                write(pos.x,pos.y,pos.z,std::bit_cast<uint32_t>(value)&0x3fffffffu);
            linkBricks();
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
        glProgramUniform1i(compute,glGetUniformLocation(compute,"posed"),posed);
        glDispatchCompute(GLuint(bricks.size()),1,1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);

        updateShadow();
    }

    void updateShadow() {
        static const glm::vec3 keys[] = {{.65f,.92f,.80f},{-.55f,1.f,.65f},{.9f,.32f,.54f},
                                         {-.25f,1.f,.32f},{-.84f,.35f,.66f}};
        light=glm::normalize(state.backdrop==StudioBackdrop::Soft ? glm::vec3(-.56f,1.15f,1.f) :
                             state.backdrop==StudioBackdrop::Matte ? glm::vec3(.58f,.74f,.98f) : keys[int(state.environment)]);
        if (state.lightYawDegrees!=0 || state.lightLift!=0) {
            const float yaw=glm::atan(light.x,light.z)+glm::radians(state.lightYawDegrees);
            // Stay clear of the shadow camera's vertical up vector.
            const float pitch=glm::mix(glm::asin(light.y),glm::radians(state.lightLift<0 ? 2.f : 88.f),
                                       glm::abs(state.lightLift));
            light={glm::sin(yaw)*glm::cos(pitch),glm::sin(pitch),glm::cos(yaw)*glm::cos(pitch)};
        }
        glm::vec3 center(0,bodyHeight*.45f,0);
        float r = frameHeight*.85f;
        glm::mat4 lightProj = glm::ortho(-r,r,-r,r,.01f,6*r) *
                              glm::lookAt(center+light*(3*r),center,glm::vec3(0,1,0));
        matrix(surface,"lightProj",lightProj);
        if (state.backdrop==StudioBackdrop::Soft)
            matrix(sky,"floorProj",lightProj*glm::scale(glm::mat4(1),glm::vec3(frameHeight/70)));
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
        const bool soft=state.backdrop==StudioBackdrop::Soft;
        const bool studio=state.backdrop!=StudioBackdrop::Environment;
        glBindTextureUnit(0,shadow);
        glUniform1i(glGetUniformLocation(sky,"environment"),soft ? -2 : studio ? -1 : int(state.environment));
        if (soft) glUniform4fv(glGetUniformLocation(sky,"contacts[0]"),4,glm::value_ptr(display().contacts[0]));
        if (studio) {
            // Reconstruct floor rays in turntable cells for both camera projections.
            auto origin=eye*(70.f/frameHeight);
            glUniform3fv(glGetUniformLocation(sky,"origin"),1,glm::value_ptr(origin));
            glUniform2f(glGetUniformLocation(sky,"lens"),2.f/projection[1][1],orbit.orthographic ? 70.f/frameHeight : 0.f);
        }
        glProgramUniform1i(surface,glGetUniformLocation(surface,"studio"),studio);
        glProgramUniform1i(surface,glGetUniformLocation(surface,"environment"),int(state.environment));
        glUniform2f(glGetUniformLocation(sky,"resolution"),float(width),float(height));
        auto rotation = glm::transpose(glm::mat3(view));
        glUniformMatrix3fv(glGetUniformLocation(sky,"camera"),1,GL_FALSE,glm::value_ptr(rotation));
        glDrawArrays(GL_TRIANGLES,0,3);
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glProgramUniform3fv(surface,glGetUniformLocation(surface,"eye"),1,glm::value_ptr(eye));
        glProgramUniform3fv(surface,glGetUniformLocation(surface,"key"),1,glm::value_ptr(light));
        glProgramUniform1i(surface,glGetUniformLocation(surface,"edges"),state.show_voxel_edges);
        glProgramUniform1i(surface,glGetUniformLocation(surface,"boneColors"),state.show_bones);
        glProgramUniform1i(surface,glGetUniformLocation(surface,"piece"),piece);
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        draw(surface,projection*view);
        glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        if (!state.show_bones && state.bloom && (emitters & visibleMaterials).any()) drawBloom();
        if (!targets.empty() || !rejected.empty() || state.volume || state.show_bounds || state.show_rig_joints || state.show_sockets) {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glUseProgram(wire);
            matrix(wire,"viewProj",projection*view);
            glUniform1f(glGetUniformLocation(wire,"characterSize"),cellSize);
            glUniform2f(glGetUniformLocation(wire,"screen"),float(width),float(height));
            auto style=[&](glm::vec3 tint,glm::vec3 extent) {
                glUniform3fv(glGetUniformLocation(wire,"ink"),1,glm::value_ptr(tint));
                glUniform3fv(glGetUniformLocation(wire,"extent"),1,glm::value_ptr(extent));
            };
            auto box=[&](CellVolume volume,glm::vec3 tint) {
                auto [a,b]=volume;
                style(tint,{float(b.x-a.x),float(b.y-a.y),float(b.z-a.z)});
                glUniform1i(glGetUniformLocation(wire,"cellCount"),1);
                glUniform3f(glGetUniformLocation(wire,"cells[0]"),float(a.x),float(a.y),float(a.z));
                glDrawArraysInstanced(GL_TRIANGLES,0,72,2);
            };
            if (state.show_bounds) for (auto& volume:boneBounds)
                if (volume) box(*volume,{.83f,.72f,1.f});
            auto boxes=[&](const std::vector<Vec3i>& targets,glm::vec3 tint) {
                style(tint,glm::vec3(1));
                constexpr size_t batch=54;
                for (size_t start=0;start<targets.size();start+=batch) {
                    int count=int(std::min(batch,targets.size()-start));
                    std::array<GLfloat,batch*3> coords;
                    for (int i=0;i<count;++i) {
                        auto c=targets[start+i];
                        coords[3*i]=float(c.x);
                        coords[3*i+1]=float(c.y);
                        coords[3*i+2]=float(c.z);
                    }
                    glUniform1i(glGetUniformLocation(wire,"cellCount"),count);
                    glUniform3fv(glGetUniformLocation(wire,"cells[0]"),count,coords.data());
                    glDrawArraysInstanced(GL_TRIANGLES,0,72,2*count);
                }
            };
            boxes(targets,subtract ? glm::vec3(1,.55,.21) : glm::vec3(.16,1,.87));
            boxes(rejected,{1,.12f,.34f});
            // The physical rig and editing volume stay fixed across LOD changes.
            glUniform1f(glGetUniformLocation(wire,"characterSize"),nativeSize);
            if (state.volume) box(*state.volume,{.36f,.69f,1.f});
            auto markers=[&](const auto& points,int radius,glm::vec3 tint) {
                for (auto [x,y,z]:points)
                    box({{x-radius,y-radius,z-radius},{x+radius,y+radius,z+radius}},tint);
            };
            if (state.show_rig_joints) markers(display().joints,nativeSize<.01f ? 2 : 1,{1,.7f,.12f});
            if (state.show_sockets) markers(display().sockets,nativeSize<.01f ? 4 : 2,{.05f,1,1});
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
