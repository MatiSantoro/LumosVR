#pragma once
#include <android/bitmap.h>
#include "hand_mask.h"
#include "orb.h"

struct Draw {
    struct Vertex {
        V p;
        float u, v;
        V color;
        float alpha, kind, z;
    };
    std::vector<Vertex> batch;
    GLuint program = 0, buffer = 0, texture = 0, fbo = 0;
    V right, up;
    HandMask mask;
    GLuint depth = 0;
    int depthWidth = 0, depthHeight = 0;
    static constexpr int layers = 64;
    std::string captions[layers];
    int nextCaption = 0;
    V rayA, rayB;
    float pullIntoOrb = 0;
    PalmBend palmBend;
    float time = 0;
    void begin() {
        pullIntoOrb = 0;
        batch.clear();
        mask.vertices.clear();
    }
    static GLuint shader(GLenum type, const char* code) {
        GLuint id = glCreateShader(type);
        glShaderSource(id, 1, &code, nullptr);
        glCompileShader(id);
        GLint good;
        glGetShaderiv(id, GL_COMPILE_STATUS, &good);
        if (!good) {
            char reason[512];
            glGetShaderInfoLog(id, 512, nullptr, reason);
            throw std::runtime_error(reason);
        }
        return id;
    }
    void init() {
        const char* vs = R"(#version 300 es
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=2) in vec4 color;
layout(location=3) in float kind;
layout(location=4) in float depthAxis;
uniform mat3 axes;
uniform vec3 origin;
uniform vec4 frustum;
out vec3 world;
out vec2 q;
out vec3 local;
out vec4 c;
flat out int mode;
void main(){
    vec3 p=(position-origin)*axes;
    gl_Position=vec4((2.*p.xy+frustum.zw*p.z)/frustum.xy, -p.z-.04, -p.z);
    world=position; local=vec3(uv,depthAxis); q=uv; c=color; mode=int(kind);
})";
        const char* fs = R"(#version 300 es
precision highp float;
in vec3 world;
in vec2 q;
in vec3 local;
uniform vec3 origin;
uniform float time;
in vec4 c;
flat in int mode;
uniform highp sampler2DArray label;

out vec4 frag;
float segment(vec2 q,vec2 a,vec2 b){
    vec2 v=b-a;
    return length(q-a-v*clamp(dot(q-a,v)/dot(v,v),0.,1.));
}
void main(){
    float d=length(q);
    vec3 tint=c.rgb;
    float a=c.a;
    if(mode>=10){
        vec4 tex=texture(label,vec3(vec2(q.x,-q.y)*.5+.5,float(mode-10)));
        a*=tex.a;
        tint=tex.rgb/max(.001,tex.a);
    }else if(mode==7 || mode==8 || mode==-2){
        vec3 n=normalize(local);
        vec3 v=normalize(origin-world);
        float view=dot(n,v);
        if(view<=0.)discard;
        if(mode==-2){
            float r=sqrt(max(0.,1.-view*view));
            float light=.76+.24*sin(dot(n,vec3(5.,3.,1.))+time*2.);
            float edge=exp(-550.*(r-.945)*(r-.945));
            tint=vec3(.014,.009,.035)+light*(edge*vec3(.98,.85,1.)+pow(r,7.)*vec3(.36,.16,.85));
        }else if(mode==8){
            float r2=1.-view*view;
            a*=.69*exp(-6.*r2)*smoothstep(.0,.45,view);
        }else{
            float r=sqrt(max(0.,1.-view*view));
            float heat=exp(-2.78*r*r);
            float rim=exp(-180.*(r-.97)*(r-.97));
            tint=pow(tint,vec3(1.45))*(.42+.76*heat+.32*rim)+.18*heat;
            a*=.68+.26*heat+.16*rim;
        }
    }else if(mode==-1){
        float core=exp(-6.*d*d);
        tint=mix(tint,vec3(1.),.78*core);
        a*=(core+.32*exp(-2.5*d*d))*(1.-smoothstep(.75,1.,d));
    }else if(mode==9){
        // Icon IDs 0, 1 and 2 mean pending, warning and offline.
        float stroke=1.;
        int icon=int(local.z+.5);
        if(icon==0){
            stroke=abs(d-.43)-.078;
            if(dot(q,vec2(cos(time*5.),sin(time*5.)))>.285)stroke=1.;
        }else if(icon==1){
            stroke=min(segment(q,vec2(0.,-.06),vec2(0.,.43))-.083,length(q-vec2(0.,-.36))-.096);
        }else{
            stroke=min(abs(d-.46)-.065,segment(q,vec2(-.38,.38),vec2(.38,-.38))-.065);
        }
        float aa=max(.012,fwidth(q.x));
        tint=mix(tint,tint.g<.5?vec3(.68,1.,.92):vec3(.04,.08,.13),1.-smoothstep(-aa,aa,stroke));
        a*=1.-smoothstep(.92-aa,.92+aa,d);
    }else if(mode==1 || mode==5){
        float core=1.-smoothstep(.085,.18,d);
        a*=min(1.,core+.97*exp(-5.*d)+.5*exp(-15.*d*d))*(1.-smoothstep(.72,1.,d));
        tint=mix(tint,vec3(1.),.78*core);
    }else if(mode==3){
        a*=1.-smoothstep(.85,.92,d);
    }else if(mode==2){
        float w=max(.014,fwidth(d));
        a*=1.-smoothstep(.02,.02+w,abs(d-.87));
    }else if(mode==4 || mode==6){
        a*=1.-smoothstep(.4,1.,abs(q.y));
    }
    frag=vec4(pow(tint,vec3(2.2))*a,a);
})";
        program = glCreateProgram();
        glAttachShader(program, shader(GL_VERTEX_SHADER, vs));
        glAttachShader(program, shader(GL_FRAGMENT_SHADER, fs));
        glLinkProgram(program);
        GLint ok;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
            throw std::runtime_error("Shader program link failed");
        glGenBuffers(1, &buffer);
        glGenFramebuffers(1, &fbo);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 512, 112, layers);
        glGenRenderbuffers(1, &depth);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
    int caption(JNIEnv* env, jobject activity, jmethodID label, const std::string& text, bool active) {
        std::string key = (active ? "+" : "-") + text;
        for (int i = 0; i < layers; i++)
            if (captions[i] == key)
                return 10 + i;
        int layer = nextCaption++ % layers;
        auto str = env->NewStringUTF(text.c_str());
        jobject bitmap = env->CallObjectMethod(activity, label, str, active);
        void* pixels = nullptr;
        if (AndroidBitmap_lockPixels(env, bitmap, &pixels) == 0) {
            glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, layer, 512, 112, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                            pixels);
            AndroidBitmap_unlockPixels(env, bitmap);
            captions[layer] = key;
        }
        env->DeleteLocalRef(bitmap);
        env->DeleteLocalRef(str);
        return 10 + layer;
    }
    void render(GLuint image, int width, int height, const XrView& view) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0);
        if (width != depthWidth || height != depthHeight) {
            depthWidth = width;
            depthHeight = height;
            glBindRenderbuffer(GL_RENDERBUFFER, depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Depth framebuffer is incomplete");
        }
        glViewport(0, 0, width, height);
        glClearColor(0, 0, 0, 0);
        glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(program);
        glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
        auto& p = view.pose;
        V axes[] = {rotate(p, {1, 0, 0}), rotate(p, {0, 1, 0}), rotate(p, {0, 0, 1})};
        glUniformMatrix3fv(glGetUniformLocation(program, "axes"), 1, GL_FALSE, &axes[0].x);
        glUniform3fv(glGetUniformLocation(program, "origin"), 1, &p.position.x);
        auto f = view.fov;
        float l = tanf(f.angleLeft), r = tanf(f.angleRight), b = tanf(f.angleDown), t = tanf(f.angleUp);
        glUniform4f(glGetUniformLocation(program, "frustum"), r - l, t - b, r + l, t + b);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glUniform1f(glGetUniformLocation(program, "time"), time);
        glEnable(GL_DEPTH_TEST);
        if (!mask.vertices.empty() && !batch.empty()) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glBufferData(GL_ARRAY_BUFFER, mask.vertices.size() * sizeof(V), mask.vertices.data(),
                         GL_STREAM_DRAW);
            glEnableVertexAttribArray(0);
            for (int i = 1; i < 5; i++)
                glDisableVertexAttribArray(i);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), nullptr);
            glDrawArrays(GL_TRIANGLES, 0, mask.vertices.size());
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        glDepthMask(GL_FALSE);
        glBufferData(GL_ARRAY_BUFFER, batch.size() * sizeof(Vertex), batch.data(), GL_STREAM_DRAW);
        for (int i = 0; i < 5; i++)
            glEnableVertexAttribArray(i);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(3 * sizeof(float)));
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(5 * sizeof(float)));
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(9 * sizeof(float)));
        glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(10 * sizeof(float)));
        glDrawArrays(GL_TRIANGLES, 0, batch.size());
        GLenum discard = GL_DEPTH_ATTACHMENT;
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &discard);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glFlush();
    }
    void quad(V p, V x, V y, int rgb, float opacity, float kind, float z = 0) {
        V c = V{float(rgb >> 16 & 255), float(rgb >> 8 & 255), float(rgb & 255)} * (1 / 255.f);
        for (int n : {0, 1, 2, 2, 1, 3}) {
            float a = (n & 1) ? 1 : -1, b = (n & 2) ? 1 : -1;
            V point = p + x * a + y * b;
            float alpha = opacity;
            if (kind == 5 || kind == 6) {
                float fade = std::clamp((rayA - rayB).length() * .22f, .01f, .21f);
                float from = ((point - rayA).length() - .10f) / fade;
                float to = (point - rayB).length();
                float end = (to - .10f) / fade;
                end += pullIntoOrb * ((to - .006f) / .105f - end);
                alpha *= smooth(std::min(from, end));
            }
            batch.push_back({point, a, b, c, alpha, kind, z});
        }
    }
    enum Icon { Pending, Warning, Offline };
    void icon(V p, V head, float radius, Icon symbol, int color) {
        auto f = facing(p, head);
        quad(p, f.right * radius, f.up * radius, color, 1, 9, symbol);
    }
    void sphere(V p, float size, int rgb, float opacity, int kind = 7) {
        if (size < .0001f || opacity < .003f)
            return;
        V c = V{float(rgb >> 16 & 255), float(rgb >> 8 & 255), float(rgb & 255)} * (1 / 255.f);
        for (V n : ((kind == 7 || kind == -2) && size > .035f ? sphereMesh<4>() : sphereMesh()))
            batch.push_back({p + n * size, n.x, n.y, c, opacity, float(kind), n.z});
    }
    void pollen(V p, float radius, int rgb, float alpha, float seed) {
        if (radius < .0001f || alpha < .003f)
            return;
        sphere(p, radius, rgb, alpha);
        // Use the same particle positions for both eyes as the orb grows.
        float small = 1 - smooth((radius - .012f) / .055f);
        float count = 420 - small * 300;
        for (int i = 0; i < count; ++i) {
            float phase = i * 2.39996f + seed;
            float y = 2 * fmodf(i * .75487767f, 1.f) - 1;
            float ring = sqrtf(1 - y * y);
            float angle = phase + time * (.24f + .19f * y);
            float depth = cbrtf(fmodf((i + 1) * .56984f, 1.f));
            V offset{ring * cosf(angle), y, ring * sinf(angle)};
            float pulse = .5f + .5f * sinf(time * 2 + phase * 7.3f);
            float size = radius * (.024f + .054f * small) * (.72f + .48f * pulse);
            float light = alpha * (.18f + .82f * pulse) * std::min(1.f, count - i);
            quad(p + offset * (radius * depth), right * size, up * size, rgb, light, -1);
        }
    }
    void palmGlow(V p, int rgb, float energy, float alpha) {
        // Move the glow without moving the center of the stream.
        float a = sinf(time * 31 + .7f * sinf(time * 13));
        float b = sinf(time * 47 + .5f * sinf(time * 19));
        float flicker = .09f * a + .055f * b;
        V offset = V{a, b, sinf(time * 37)} * .0024f;
        float size = .036f + .051f * energy;
        float light = alpha * energy * (1 + flicker);
        sphere(p, size * (1 - flicker * .5f), rgb, light * .78f, 8);
        sphere(p + offset, size * (.43f + .04f * b), rgb, light * .89f, 8);
    }
    void firefly(V p, float radius, int rgb, float alpha, float seed, bool motes = true) {
        if (rgb == blackHole) {
            sphere(p, radius * 2.4f, 0x855bff, alpha * .52f, 8);
            sphere(p, radius, 0, alpha, -2);
            return;
        }
        float phase = time * 2.5f + seed;
        radius *= 1 + .04f * sinf(phase);
        sphere(p, radius * 2.75f, rgb, alpha * .38f, 8);
        pollen(p, radius, rgb, alpha, seed);
        if (!motes || alpha < .2f)
            return;
        for (int i = 0; i < 3; i++) {
            float a = phase * (1 + .11f * i) + i * 2.0944f;
            V drift = V{cosf(a), sinf(a * .83f), sinf(a)} * (radius * 1.52f);
            sphere(p + drift, radius * (.08f + .024f * i), rgb, alpha * (.73f + .24f * cosf(a * 2)));
        }
    }
    void sprite(V p, float size, int rgb, float alpha = 1, int kind = 1) {
        quad(p, right * size, up * size, rgb, alpha, kind);
    }
    void line(V a, V b, float width, int rgb, float alpha, int kind = 4) {
        if (kind == 6 && (b - a).length() > .085f) {
            V mid = mix(a, b, .5f);
            line(a, mid, width, rgb, alpha, kind);
            line(mid, b, width, rgb, alpha, kind);
            return;
        }
        V d = (b - a) * .5f;
        V y = d.cross(right.cross(up)).unit() * width;
        quad(a + d, d * 1.04f, y, rgb, alpha, kind);
    }
    void stretched(const Stretch& s, V origin, int color) {
        float strain = s.tension * s.tension;
        float radius = s.radius();
        V axis = (s.end - origin).unit();
        V center = s.center + V{sinf(time * 31), cosf(time * 43), sinf(time * 37)} * (.009f * strain);
        size_t first = batch.size();
        if (color == blackHole)
            firefly(center, radius, color, 1, 0);
        else {
            sphere(center, radius * 1.35f + .035f, color, .42f, 8);
            pollen(center, radius, color, .93f, 1.2f);
        }
        for (size_t i = first; i < batch.size(); ++i) {
            V d = batch[i].p - center;
            float axial = d.dot(axis);
            float ripple = sinf(axial * 37 + time * 27) * cosf(d.y * 41 - time * 22);
            batch[i].p = center + d * (1 - .16f * s.tension + .095f * strain * ripple) +
                         axis * (axial * (.51f * s.tension + .08f * strain * sinf(time * 40)));
        }
    }
    void scatter(V center, int color, float k) {
        for (int i = 0; i < 170; ++i) {
            float y = (i + .5f) / 85 - 1, r = sqrtf(1 - y * y), a = i * 2.39996f;
            V dir{cosf(a) * r, y, sinf(a) * r};
            float speed = .28f + .42f * fmodf(i * .75488f, 1.f);
            V pos = center + dir * (.08f + speed * k * (2 - k)) - vertical * (.12f * k * k);
            sprite(pos, .009f + .008f * (1 - k), color, 1 - smooth(k));
        }
    }
    void pullStream(const ArcPath& path, int color, float tip, float turn, float opacity, float dust,
                    float elapsed) {
        float front = path.reveal(std::clamp(elapsed / .30f, 0.f, 1.f));
        tip = std::max(tip, front);
        V prev = path.point(0);
        for (int j = 1; j <= 48 && j - 1 < tip * 48; ++j) {
            float u = std::min(j / 48.f, tip);
            V p = path.point(u);
            line(prev, p, .0013f, color, (.43f + .17f * turn) * opacity, 6);
            if (u <= front) {
                float wave = .65f + .22f * sinf(27 * u - time * 18);
                line(prev, p, .006f, color, wave * opacity, 6);
            }
            prev = p;
        }
        if (tip < 1)
            sprite(prev, .018f, color, opacity * smooth((1 - tip) / .12f), 5);
        if (front > 0 && front < 1)
            sprite(path.point(front), .042f, color, opacity * smooth((1 - front) / .12f), 5);
        for (int i = 0; i < (front > 0 ? 56 : 10); ++i) {
            float phase = i * 2.39996f;
            float u = fmodf(dust * (1 + .11f * sinf(phase)) + i * .618f, 1.f);
            bool dense = i >= 10;
            if (u > (dense ? front : tip))
                continue;
            float alpha = dense ? .9f : .65f * std::clamp(5 + turn * 5 - i, 0.f, 1.f);
            V offset = (right * cosf(phase) + up * sinf(phase)) * (dense ? .019f : .005f);
            sprite(path.point(u, offset), (dense ? .018f : .011f) + .004f * cosf(phase), color,
                   alpha * opacity, 5);
        }
    }
    void arc(V a, V b, int color, float t, float seed, float flight = -1, float tension = 0, float fade = 0,
             float dust = -1, V palmNormal = {}, float growth = 1, float elapsed = -1) {
        rayA = a;
        rayB = b;
        if ((b - a).length() < .21f)
            return;
        bool pulse = flight >= 0;
        bool incoming = palmNormal.dot(palmNormal) > .5f;
        if (incoming && palmBend.last != t)
            palmBend.step(t, b, palmNormal);
        V axis = (incoming ? palmBend.position : b) - a;
        float span = std::min(3.f, axis.length());
        V along = axis.unit();
        V side = along.cross(vertical);
        V lift = side.cross(along);
        float bend = incoming ? span : span * (1 - .63f * tension);
        V first = (side * (.14f * cosf(seed)) + lift * (.07f + .11f * sinf(seed))) * bend;
        V second = (side * (.16f * sinf(seed * 2.3f)) + lift * (.04f + .13f * cosf(seed * 1.7f))) * bend;
        // Bend the arc sideways near the ceiling to prevent a sudden flip.
        float overhead = along.y * along.y * bend;
        first = first + V{cosf(seed), 0, sinf(seed)} * (.16f * overhead);
        second = second + V{sinf(seed * 2.3f), 0, cosf(seed * 1.7f)} * (.16f * overhead);
        if (incoming) {
            float sweep = span * .26f;
            first = first * .5f + (lift + side * (.68f * cosf(seed))) * sweep;
            second = (side * (.095f * sinf(seed)) + lift * .045f +
                      V{cosf(seed), 0, sinf(seed)} * (.16f * along.y * along.y)) *
                     span;
        }
        ArcPath path(a, b, first, second, palmNormal, incoming ? &palmBend : nullptr);
        float tip = path.reveal(growth);
        if (incoming && !pulse) {
            pullStream(path, color, tip, tension, 1 - fade, dust < 0 ? t * .45f : dust, elapsed);
            return;
        }
        auto curve = [&](float u, float strand) {
            float twist = 13 * u - t * 5 + strand * 2.0944f;
            float radius = pulse ? .026f : .006f;
            V braid = (up * sinf(twist) + right * cosf(twist)) * radius;
            return path.point(u, braid);
        };
        float trail = incoming ? 1 - smooth((flight - 1) / .32f) : 1;
        for (int k = 0; k < 3; k++) {
            V prev = a;
            for (int j = 1; j <= 48 && (j - 1) < tip * 48; j++) {
                float u = std::min(j / 48.f, tip);
                V p = curve(u, k);
                float tail = flight - u;
                float alpha =
                    pulse ? std::clamp(1 - tail * 2.2f, 0.f, 1.f) : .23f + .14f * sinf(19 * u - t * 5 + k);
                if (tension > 0)
                    alpha = .30f + .36f * tension + .13f * sinf(19 * u - t * 14 + k);
                if (!pulse) {
                    float leading = smooth(1 - (tip - u) / .115f) * smooth((1 - growth) / .12f);
                    alpha = (alpha + leading * .38f) * (1 - fade);
                }
                if (!pulse || tail >= -.01f)
                    line(prev, p, pulse ? .005f : .0018f, color, alpha * trail, 6);
                prev = p;
            }
        }
        if (growth < 1)
            sprite(curve(tip, 0), .024f, color, (1 - fade) * smooth((1 - growth) / .12f), 5);
        if (tension > 0) {
            for (int i = 0; i < 36; ++i) {
                float phase = i * 2.39996f;
                float travel = dust < 0 ? t * 1.7f : dust;
                float u = fmodf(travel * (1 + .11f * sinf(phase)) + i * .618f, 1.f);
                if (u > tip)
                    continue;
                float width = (.009f + .014f * (1 - u)) * (1 + 4 * fade * tension);
                V offset = (right * cosf(phase) + up * sinf(phase)) * width;
                float light = std::clamp(10 + tension * 26 - i, 0.f, 1.f);
                sprite(curve(u, i % 3) + offset * path.spread(u), .014f + .006f * cosf(phase), color,
                       light * (1 - fade), 5);
            }
            return;
        }
        for (int i = 0; i < (pulse ? 26 : 6); i++) {
            float u = pulse ? flight - i * .012f : fmodf(t * .45f + i / 6.f, 1.f);
            if (u > 0 && u < tip)
                sprite(curve(u, i % 3), pulse ? .039f - i * .0012f : .016f, color,
                       pulse ? .58f * trail : .62f * (1 - fade), 5);
        }
        if (pulse && flight <= 1.f) {
            float opacity = smooth(flight / .075f) * smooth((1 - flight) / .11f);
            if (incoming)
                sphere(curve(flight, 0), .052f, color, opacity, 8);
            else
                firefly(curve(flight, 0), .018f, color, opacity, 0, false);
        }
    }
};
