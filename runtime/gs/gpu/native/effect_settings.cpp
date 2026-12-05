#include "gs/gpu/native/effect_settings.h"
#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <string>

std::uint32_t dofStrengthOf(long percent) {return std::uint32_t(std::clamp(percent,0L,100L)*256/100);}

EffectSettings& effectSettings() {
    static EffectSettings settings;
    static const bool read=[] {
        if(const char* outline=std::getenv("BT2_OUTLINE"); outline && *outline) {
            const auto found=std::find(std::begin(outline_names),std::end(outline_names),std::string_view(outline));
            if(found==std::end(outline_names))throw std::runtime_error(std::string("BT2_OUTLINE: no outline named '")+outline+"' (fine, thick, game, original, off)");
            settings.outline=Outline(found-std::begin(outline_names));
        }
        if(const char* strength=std::getenv("BT2_DOF_STRENGTH"); strength && *strength)settings.dof_strength=dofStrengthOf(std::strtol(strength,nullptr,10));
        if(const char* glare=std::getenv("BT2_GLARE"); glare && std::string_view(glare)=="0")settings.glare=false;
        if(const char* tint=std::getenv("BT2_DEPTH_TINT"); tint && std::string_view(tint)=="0")settings.depth_tint=false;
        return true;
    }();
    (void)read;
    return settings;
}
