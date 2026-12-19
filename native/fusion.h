#pragma once
#include "spatial.h"
#include <array>

// Two-hand color fusion is intentionally a small state machine separate from
// lamp aiming. The second color is retained if tracking drops briefly.
struct ColorFusion {
    int secondaryColor = 0;
    float nearSince = -1, lostSince = -1, last = -1;
    bool preview = false;
    bool merging = false;
    float mergeStarted = -1;
    int mergeFrom = 0, mergeTo = 0;
    V previewCenter;

    void reset() { *this = {}; }
    bool holding() const { return secondaryColor != 0 || merging; }
    float progress(float t, float duration = Config::fusionAnimationSeconds) const {
        return merging ? std::clamp((t - mergeStarted) / duration, 0.f, 1.f) : 0.f;
    }
    int animatedColor(float t, float duration = Config::fusionAnimationSeconds) const {
        float p=progress(t,duration);
        p=p*p*(3.f-2.f*p);
        return mixOklab(mergeFrom,mergeTo,p);
    }

    static int mixOklab(int a, int b, float amount = .5f) {
        auto linear = [](float v) { v /= 255.f; return v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f); };
        auto lab = [&](int c) {
            float r=linear((c>>16)&255), g=linear((c>>8)&255), bl=linear(c&255);
            float l=cbrtf(.4122214708f*r+.5363325363f*g+.0514459929f*bl);
            float m=cbrtf(.2119034982f*r+.6806995451f*g+.1073969566f*bl);
            float s=cbrtf(.0883024619f*r+.2817188376f*g+.6299787015f*bl);
            return std::array<float,3>{.2104542553f*l+.7936177850f*m-.0040720468f*s,
                1.9779984951f*l-2.4285922050f*m+.4505937099f*s,
                .0259040371f*l+.7827717662f*m-.8086757660f*s};
        };
        auto x=lab(a), y=lab(b); for(int i=0;i<3;i++) x[i]=x[i]*(1-amount)+y[i]*amount;
        float l=x[0]+.3963377774f*x[1]+.2158037573f*x[2];
        float m=x[0]-.1055613458f*x[1]-.0638541728f*x[2];
        float s=x[0]-.0894841775f*x[1]-1.2914855480f*x[2]; l=l*l*l;m=m*m*m;s=s*s*s;
        auto encode=[](float v){v=std::clamp(v,0.f,1.f);float q=v<=.0031308f?12.92f*v:1.055f*powf(v,1/2.4f)-.055f;return int(std::round(q*255));};
        return (encode(4.0767416621f*l-3.3077115913f*m+.2309699292f*s)<<16)|
               (encode(-1.2684380046f*l+2.6097574011f*m-.3413193965f*s)<<8)|
               encode(-.0041960863f*l-.7034186147f*m+1.7076147010f*s);
    }

    static int mixSrgb(int a,int b,float t=.5f) {
        auto ch=[&](int shift){return int(std::round(((a>>shift)&255)*(1-t)+((b>>shift)&255)*t));};
        return (ch(16)<<16)|(ch(8)<<8)|ch(0);
    }
    static int mixLinearRgb(int a,int b,float t=.5f) {
        auto lin=[](int c){float v=c/255.f;return v<=.04045f?v/12.92f:powf((v+.055f)/1.055f,2.4f);};
        auto enc=[](float v){v=std::clamp(v,0.f,1.f);float q=v<=.0031308f?12.92f*v:1.055f*powf(v,1/2.4f)-.055f;return int(std::round(q*255));};
        auto ch=[&](int shift){return enc(lin((a>>shift)&255)*(1-t)+lin((b>>shift)&255)*t);};
        return (ch(16)<<16)|(ch(8)<<8)|ch(0);
    }
    static int mix(int a,int b,FusionMix algorithm=Config::fusionMix) {
        switch(algorithm) {
            case FusionMix::Srgb:return mixSrgb(a,b);
            case FusionMix::LinearRgb:return mixLinearRgb(a,b);
            default:return mixOklab(a,b);
        }
    }

    // Call every frame. Confirmation requires both hands pinched while the
    // preview is stable; this prevents a casual brush from merging colors.
    bool step(float t, int primaryColor, const Hand& primary, const Hand& secondary,
              V primaryOrb, V secondaryOrb, float fusionDistance, float previewSeconds,
              float animationSeconds, int& result) {
        result = 0;
        if (!holding()) return false;
        if (merging) {
            if (primary.valid && secondary.valid) previewCenter=(primaryOrb+secondaryOrb)*.5f;
            if (t-mergeStarted < animationSeconds) return false;
            result=mergeTo;
            reset();
            return true;
        }
        if (!primary.valid || !secondary.valid) {
            if (lostSince < 0) lostSince=t;
            preview=false; nearSince=-1;
            if (t-lostSince > 2.f) reset();
            return false;
        }
        lostSince=-1;
        bool near=(primaryOrb-secondaryOrb).length() <= fusionDistance;
        if (near) {
            if (nearSince < 0) nearSince=t;
            preview = t-nearSince >= previewSeconds;
            previewCenter=(primaryOrb+secondaryOrb)*.5f;
        } else { nearSince=-1; preview=false; }
        if (preview && primary.pinch && secondary.pinch) {
            merging=true;
            mergeStarted=t;
            mergeFrom=primaryColor;
            mergeTo=mix(primaryColor, secondaryColor);
            previewCenter=(primaryOrb+secondaryOrb)*.5f;
        }
        last=t;
        return false;
    }

};
