#include "PCH.h"

#include "NiBookPageApplier.h"

#include "Logging.h"

#include <unordered_set>

namespace immersive_reading
{
    namespace
    {
        constexpr auto kNormalTextureSlot = static_cast<RE::BSTextureSet::Texture>(1);

        void CollectTriShapesByName(RE::NiAVObject* root, const RE::BSFixedString& name,
            std::vector<RE::BSTriShape*>& out,
            std::unordered_set<RE::BSTriShape*>& seen)
        {
            if (!root) {
                return;
            }

            std::vector<RE::NiAVObject*> stack;
            stack.push_back(root);
            while (!stack.empty()) {
                auto* current = stack.back();
                stack.pop_back();
                if (!current) {
                    continue;
                }

                if (current->name == name) {
                    if (auto* tri = current->AsTriShape()) {
                        if (seen.insert(tri).second) {
                            out.push_back(tri);
                        }
                    }
                }

                if (auto* node = current->AsNode()) {
                    const auto& children = node->GetChildren();
                    for (auto& child : children) {
                        if (child) {
                            stack.push_back(child.get());
                        }
                    }
                }
            }
        }
    }

    NiBookPageApplier::NiBookPageApplier(RE::TESObjectREFR* bookRefr)
        : bookRefr_(bookRefr)
    {}

    void NiBookPageApplier::SetRefr(RE::TESObjectREFR* bookRefr)
    {
        bookRefr_ = bookRefr;
        uniqueMaterialShapes_.clear();
        pinnedTexturePaths_.clear();
    }

    bool NiBookPageApplier::HasReady3D() const
    {
        if (!bookRefr_) {
            return false;
        }
        return bookRefr_->Get3D(false) || bookRefr_->Get3D(true);
    }

    std::optional<std::string> NiBookPageApplier::GetDiffuseTexturePath(const char* shapeName) const
    {
        if (!bookRefr_ || !shapeName || shapeName[0] == '\0') {
            return std::nullopt;
        }

        auto tris = FindTriShapesByName(RE::BSFixedString(shapeName));
        if (tris.empty()) {
            return std::nullopt;
        }

        for (auto* tri : tris) {
            if (!tri) {
                continue;
            }

            auto* prop = GetLightingShaderProperty(tri);
            if (!prop) {
                continue;
            }

            auto* mat = GetLightingMaterial(prop);
            if (!mat) {
                continue;
            }

            auto current = mat->GetTextureSet();
            if (auto* set = netimmerse_cast<RE::BSShaderTextureSet*>(current.get())) {
                if (const auto* path = set->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
                    path && path[0] != '\0') {
                    return std::string(path);
                }
            }

            if (mat->diffuseTexture && !mat->diffuseTexture->name.empty()) {
                return std::string(mat->diffuseTexture->name.c_str());
            }
        }

        return std::nullopt;
    }

    bool NiBookPageApplier::HasTriShape(const char* shapeName) const
    {
        if (!bookRefr_ || !shapeName || shapeName[0] == '\0') {
            return false;
        }

        auto tris = FindTriShapesByName(RE::BSFixedString(shapeName));
        return !tris.empty();
    }

    std::vector<RE::BSTriShape*> NiBookPageApplier::FindTriShapesByName(const RE::BSFixedString& name) const
    {
        std::vector<RE::BSTriShape*> result;
        if (!bookRefr_) {
            return result;
        }

        std::unordered_set<RE::BSTriShape*> seen;

        for (bool firstPerson : { true, false }) {
            if (auto* root = bookRefr_->Get3D(firstPerson)) {
                if (auto* obj = root->GetObjectByName(name)) {
                    if (auto* tri = obj->AsTriShape()) {
                        if (seen.insert(tri).second) {
                            result.push_back(tri);
                        }
                    }
                }
                CollectTriShapesByName(root, name, result, seen);
            }
        }

        if (auto* obj = bookRefr_->GetNodeByName(name)) {
            if (auto* tri = obj->AsTriShape()) {
                if (seen.insert(tri).second) {
                    result.push_back(tri);
                }
            }
        }

        return result;
    }

    RE::BSLightingShaderProperty* NiBookPageApplier::GetLightingShaderProperty(RE::BSTriShape* tri)
    {
        if (!tri) {
            return nullptr;
        }

        auto& geomRT = tri->GetGeometryRuntimeData();
        for (auto idx : { RE::BSGeometry::States::kProperty, RE::BSGeometry::States::kEffect }) {
            if (auto* prop = geomRT.properties[idx].get()) {
                if (auto* lighting = netimmerse_cast<RE::BSLightingShaderProperty*>(prop)) {
                    return lighting;
                }
            }
        }

        return nullptr;
    }

    RE::BSLightingShaderMaterialBase* NiBookPageApplier::GetLightingMaterial(RE::BSLightingShaderProperty* shaderProp)
    {
        if (!shaderProp || !shaderProp->material) {
            return nullptr;
        }

        if (shaderProp->GetMaterialType() != RE::BSShaderMaterial::Type::kLighting) {
            return nullptr;
        }

        return static_cast<RE::BSLightingShaderMaterialBase*>(shaderProp->material);
    }

    RE::BSShaderTextureSet* NiBookPageApplier::EnsureShaderTextureSet(RE::BSLightingShaderMaterialBase* mat)
    {
        if (!mat) {
            return nullptr;
        }

        auto current = mat->GetTextureSet();
        if (auto* already = netimmerse_cast<RE::BSShaderTextureSet*>(current.get())) {
            return already;
        }

        auto* created = RE::BSShaderTextureSet::Create();
        if (!created) {
            return nullptr;
        }

        if (mat->diffuseTexture && !mat->diffuseTexture->name.empty()) {
            created->SetTexturePath(RE::BSTextureSet::Texture::kDiffuse, mat->diffuseTexture->name.c_str());
        }

        mat->SetTextureSet(RE::NiPointer<RE::BSTextureSet>(created));
        return created;
    }

    RE::BSShaderTextureSet* NiBookPageApplier::CloneTextureSet(RE::BSLightingShaderMaterialBase* mat)
    {
        if (!mat) {
            return nullptr;
        }

        auto* created = RE::BSShaderTextureSet::Create();
        if (!created) {
            return nullptr;
        }

        auto current = mat->GetTextureSet();
        auto* existing = netimmerse_cast<RE::BSShaderTextureSet*>(current.get());
        if (!existing) {
            return created;
        }

        for (std::uint32_t i = 0; i < RE::BSTextureSet::Texture::kTotal; ++i) {
            const auto texType = static_cast<RE::BSTextureSet::Texture>(i);
            if (const auto* path = existing->GetTexturePath(texType); path && path[0] != '\0') {
                created->SetTexturePath(texType, path);
            }
        }

        return created;
    }

    bool NiBookPageApplier::EnsureUniqueMaterial(RE::BSTriShape* tri, RE::BSLightingShaderProperty* shaderProp)
    {
        if (!tri || !shaderProp) {
            return false;
        }

        if (uniqueMaterialShapes_.contains(tri)) {
            return true;
        }

        auto* baseMat = GetLightingMaterial(shaderProp);
        if (!baseMat) {
            return false;
        }

        auto* cloned = baseMat->Create();
        auto* clonedLighting = static_cast<RE::BSLightingShaderMaterialBase*>(cloned);
        if (!clonedLighting) {
            return false;
        }

        clonedLighting->CopyMembers(baseMat);
        clonedLighting->CopyBaseMembers(baseMat);

        if (auto* newSet = CloneTextureSet(baseMat)) {
            clonedLighting->SetTextureSet(RE::NiPointer<RE::BSTextureSet>(newSet));
        }

        shaderProp->SetMaterial(clonedLighting, true);
        uniqueMaterialShapes_.insert(tri);
        return true;
    }

    namespace
    {
        RE::NiPointer<RE::NiSourceTexture> LoadSourceTexture(const char* path)
        {
            if (!path || path[0] == '\0') {
                log::Warn("SWAP", "LoadSourceTexture: empty path");
                return {};
            }

            RE::NiPointer<RE::NiTexture> tex;
            RE::BSShaderManager::GetTexture(path, true, tex, false);
            if (!tex) {
                log::Warn("SWAP", "LoadSourceTexture: GetTexture failed for '{}'", path);
                return {};
            }

            if (auto* src = netimmerse_cast<RE::NiSourceTexture*>(tex.get())) {
                return RE::NiPointer<RE::NiSourceTexture>(src);
            }

            log::Warn("SWAP", "LoadSourceTexture: not a NiSourceTexture for '{}'", path);
            return {};
        }
    }

    bool NiBookPageApplier::ApplyPageTexture(const char* pageShapeName, const char* texturePath)
    {
        return ApplyPageTexture(pageShapeName, texturePath, nullptr);
    }

    bool NiBookPageApplier::ApplyPageTexture(const char* pageShapeName, const char* diffusePath, const char* normalPath)
    {
        if (!bookRefr_ || !pageShapeName || !diffusePath) {
            return false;
        }

        if (diffusePath[0] == '\0') {
            log::Warn("SWAP", "empty texture path for {}", pageShapeName);
            return false;
        }

        auto tris = FindTriShapesByName(RE::BSFixedString(pageShapeName));
        if (tris.empty()) {
            log::Debug("SWAP", "tri-shape not found: {}", pageShapeName);
            return false;
        }

        bool anyOk = false;
        for (auto* tri : tris) {
            if (!tri) {
                continue;
            }

            auto* prop = GetLightingShaderProperty(tri);
            if (!prop) {
                log::Debug("SWAP", "lighting shader property not found: {}", pageShapeName);
                continue;
            }

            if (!EnsureUniqueMaterial(tri, prop)) {
                log::Debug("SWAP", "material clone failed: {}", pageShapeName);
                continue;
            }

            auto* mat = GetLightingMaterial(prop);
            if (!mat) {
                log::Debug("SWAP", "lighting material not found: {}", pageShapeName);
                continue;
            }

            auto* set = EnsureShaderTextureSet(mat);
            if (!set) {
                log::Debug("SWAP", "texture set create failed: {}", pageShapeName);
                continue;
            }

            if (auto it = pinnedTexturePaths_.find(tri); it != pinnedTexturePaths_.end()) {
                it->second.diffuse = RE::BSFixedString(diffusePath);
                it->second.normal = normalPath && normalPath[0] != '\0'
                    ? RE::BSFixedString(normalPath)
                    : RE::BSFixedString();
            } else {
                PinnedTexturePaths pinned{};
                pinned.diffuse = RE::BSFixedString(diffusePath);
                if (normalPath && normalPath[0] != '\0') {
                    pinned.normal = RE::BSFixedString(normalPath);
                }
                pinnedTexturePaths_.emplace(tri, std::move(pinned));
            }

            const auto& pinned = pinnedTexturePaths_.at(tri);
            set->SetTexturePath(RE::BSTextureSet::Texture::kDiffuse, pinned.diffuse.c_str());
            if (auto newTex = LoadSourceTexture(pinned.diffuse.c_str()); newTex) {
                mat->diffuseTexture = newTex;
                anyOk = true;
            } else {
                log::Warn("SWAP", "cannot load diffuse texture: {}", pinned.diffuse.c_str());
                continue;
            }

            if (!pinned.normal.empty()) {
                set->SetTexturePath(kNormalTextureSlot, pinned.normal.c_str());
                if (auto normalTex = LoadSourceTexture(pinned.normal.c_str()); !normalTex) {
                    log::Warn("SWAP", "cannot load normal texture: {}", pinned.normal.c_str());
                } else {
                    mat->normalTexture = normalTex;
                    log::Debug("SWAP", "{} normal -> {}", pageShapeName, pinned.normal.c_str());
                }
            }
        }

        if (anyOk) {
            log::Info("SWAP", "{} diffuse -> {}", pageShapeName, diffusePath);
        }

        return anyOk;
    }
}
