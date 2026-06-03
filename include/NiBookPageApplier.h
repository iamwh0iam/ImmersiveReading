#pragma once

#include "PCH.h"

#include "BookPageTextureManager.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace immersive_reading
{
    class NiBookPageApplier final : public IPageTextureApplier
    {
    public:
        explicit NiBookPageApplier(RE::TESObjectREFR* bookRefr);

        bool ApplyPageTexture(const char* pageShapeName, const char* texturePath) override;
        bool ApplyPageTexture(const char* pageShapeName, const char* diffusePath, const char* normalPath);
        bool HasReady3D() const override;
        std::optional<std::string> GetDiffuseTexturePath(const char* shapeName) const;
        bool HasTriShape(const char* shapeName) const;

        void SetRefr(RE::TESObjectREFR* bookRefr);

    private:
        struct PinnedTexturePaths
        {
            RE::BSFixedString diffuse;
            RE::BSFixedString normal;
        };

        std::vector<RE::BSTriShape*> FindTriShapesByName(const RE::BSFixedString& name) const;
        static RE::BSLightingShaderProperty* GetLightingShaderProperty(RE::BSTriShape* tri);
        static RE::BSLightingShaderMaterialBase* GetLightingMaterial(RE::BSLightingShaderProperty* shaderProp);
        static RE::BSShaderTextureSet* EnsureShaderTextureSet(RE::BSLightingShaderMaterialBase* mat);
        static RE::BSShaderTextureSet* CloneTextureSet(RE::BSLightingShaderMaterialBase* mat);
        bool EnsureUniqueMaterial(RE::BSTriShape* tri, RE::BSLightingShaderProperty* shaderProp);
        RE::TESObjectREFR* bookRefr_ = nullptr;
        std::unordered_set<const RE::BSTriShape*> uniqueMaterialShapes_{};
        std::unordered_map<const RE::BSTriShape*, PinnedTexturePaths> pinnedTexturePaths_{};
    };
}