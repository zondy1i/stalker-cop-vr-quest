#pragma once
namespace copvr::temporal {
inline constexpr char fullscreen[]=R"GLSL(#version 300 es
precision highp float;
out vec2 uv;
void main(){
    uv=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
    gl_Position=vec4(uv*2.0-1.0,0.0,1.0);
}
)GLSL";

inline constexpr char boxVertex[]=R"GLSL(#version 300 es
precision highp float;
layout(location=0) in vec4 axisX;
layout(location=1) in vec4 axisY;
layout(location=2) in vec4 axisZ;
layout(location=3) in vec4 oldX;
layout(location=4) in vec4 oldY;
layout(location=5) in vec4 oldZ;
layout(location=6) in vec4 center;
uniform mat4 view;
uniform vec4 lens;
flat out vec4 bx,by,bz,px,py,pz;
flat out vec3 origin;
flat out float part;
out vec2 uv;
void main(){
    bx=axisX;by=axisY;bz=axisZ;px=oldX;py=oldY;pz=oldZ;origin=center.xyz;part=center.w;
    vec3 c=(view*vec4(origin,1.0)).xyz;
    // A scaled skeleton may shear an oriented box. Its reciprocal basis
    // maps world points back to local coordinates even when axes aren't perpendicular.
    float det=dot(axisX.xyz,cross(axisY.xyz,axisZ.xyz));
    bx.xyz=cross(axisY.xyz,axisZ.xyz)/det;
    by.xyz=cross(axisZ.xyz,axisX.xyz)/det;
    bz.xyz=cross(axisX.xyz,axisY.xyz)/det;
    // Project the view-space bounds, including boxes crossing the eye plane.
    // Avoid a full-screen fragment pass per nearby hip or shoulder.
    mat3 axes=mat3(view)*mat3(axisX.xyz,axisY.xyz,axisZ.xyz);
    vec3 r=abs(axes[0])*(bx.w+.008)+abs(axes[1])*(by.w+.008)+abs(axes[2])*(bz.w+.008);
    vec2 side=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*2.0-1.0;
    vec2 edge=c.xy+side*r.xy;
    vec2 z=max(vec2(.01),c.z-mix(vec2(-r.z),vec2(r.z),greaterThanEqual(edge*side,vec2(0.0))));
    vec2 ndc=edge/z*lens.xy+lens.zw;
    if(c.z+r.z<.05) ndc=vec2(2.0);
    gl_Position=vec4(ndc,0.0,1.0);
    uv=ndc*.5+.5;
}
)GLSL";

inline constexpr char common[]=R"GLSL(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2DArray;
precision highp sampler2D;
in vec2 uv;
layout(location=0) out vec4 result;
uniform sampler2DArray posTex;
uniform mat4 invView;
uniform vec4 lens;
uniform vec2 planes,jitter,invMotionSize;
uniform int eye,hardwareDepth;
float decodeSceneZ(vec4 sampleZ){
    if(hardwareDepth==0) return sampleZ.z;
    // The X-Ray eye matrix maps near/far to NDC 0/1. GLES then maps
    // NDC to window depth 0.5/1. The cleared depth value denotes sky.
    if(!(sampleZ.x>0.0 && sampleZ.x<1.0)) return 0.0;
    float d=max(0.0,2.0*sampleZ.x-1.0);
    return planes.x*planes.y/(planes.x+(1.0-d)*(planes.y-planes.x));
}
float sceneZ(vec2 at){
    ivec2 size=textureSize(posTex,0).xy;
    return decodeSceneZ(texelFetch(posTex,ivec3(clamp(ivec2(at*vec2(size)),ivec2(0),size-1),eye),0));
}
// Both the motion proxy and the compositor must see the same surface.
float motionZ(vec2 at,out bool mixedDepth,out float centerZ,out bool supported){
    float z=sceneZ(at);
    centerZ=z;
    vec2 h=1.0/vec2(textureSize(posTex,0).xy);
    vec4 taps=vec4(sceneZ(at+h),sceneZ(at-h),sceneZ(at+vec2(h.x,-h.y)),sceneZ(at+vec2(-h.x,h.y)));
    taps=mix(vec4(planes.y),taps,greaterThanEqual(taps,vec4(planes.x)));
    float n=min(min(taps.x,taps.y),min(taps.z,taps.w));
    float farTap=max(max(taps.x,taps.y),max(taps.z,taps.w));
    // A flat foreground often intersects a loose bone box at close contact.
    // Require support on both diagonals. A steep face can have constant
    // depth along one diagonal and a real edge along the other.
    float limit=farTap>z*1.01 ? max(.00012,z*.00078) : max(.00009,z*.00025);
    bvec4 aligned=lessThan(abs(taps-z),vec4(limit));
    vec2 curvature=abs(taps.xz+taps.yw-2.*z);
    bool plane=max(curvature.x,curvature.y)<max(.000045,z*.00018);
    mixedDepth=!(z>=planes.x) || (max(z,farTap)-min(z,n)>.0005 && !plane);
    supported=z>=planes.x && (plane || (any(aligned.xy) && any(aligned.zw)));
    if(supported && !plane && farTap>z+max(.08,.2*z) && n>=z-.001){
        // A thin foreground strip can miss all coarse raster centers.
        // Confirm that both sides end before admitting a bone fallback.
        vec2 side=vec2(taps.x+taps.z-taps.y-taps.w,taps.x+taps.w-taps.y-taps.z);
        vec2 hop=abs(side.x)>abs(side.y) ? vec2(sign(side.x),0.0) : vec2(0.0,sign(side.y));
        float other=sceneZ(at-3.0*h*hop);
        if(other<planes.x || other>z+max(.08,.2*z))supported=false;
    }
    // Keep near silhouettes when reducing the scene to the motion grid.
    return n<1.6 && (!(z>=planes.x) || z>n+.08) ? n : z;
}
vec3 eyePoint(vec2 at,float z){
    vec2 ray=(at*2.0-1.0-lens.zw)/lens.xy;
    return vec3(ray*z,z);
}
)GLSL";

inline constexpr char boxFragment[]=R"GLSL(
flat in vec4 bx,by,bz,px,py,pz;
flat in vec3 origin;
flat in float part;
void main(){
    // All three passes must round to the same scene texel. Interpolated
    // UVs on independently projected boxes may straddle a texel boundary.
    vec2 sampleUV=gl_FragCoord.xy*invMotionSize;
    bool mixedDepth,supported;
    float centerZ;
    float z=motionZ(sampleUV+jitter,mixedDepth,centerZ,supported);
    mat3 axes=mat3(bx.xyz,by.xyz,bz.xyz);
    bool wrist=part==1.0;
    bool equipment=part==2.0 || part==4.0;
    if(part>=3.0 && supported && z==centerZ)discard;
    if(wrist){
        // The watch and display glass are drawn after the position buffer.
        // Intersect in local coordinates and retain closer fingers/geometry.
        vec3 h=vec3(bx.w,by.w,bz.w);
        vec3 start=(invView[3].xyz-origin)*axes;
        vec3 dir=(mat3(invView)*vec3((sampleUV*2.0-1.0-lens.zw)/lens.xy,1.0))*axes;
        vec3 invDir=mix(vec3(-1.0),vec3(1.0),greaterThanEqual(dir,vec3(0.0)))/max(abs(dir),vec3(1.e-6));
        vec3 a=(-h-start)*invDir, b=(h-start)*invDir;
        vec3 lo=min(a,b),hi=max(a,b);
        float entry=max(max(lo.x,lo.y),lo.z);
        if(entry<planes.x || entry>min(min(hi.x,hi.y),hi.z) || (z>=planes.x && z<entry-.004)) discard;
        z=entry;
    }
    if(!(z>=planes.x && z<=planes.y)) discard;
    vec3 offset=(invView[3].xyz-origin)+mat3(invView)*eyePoint(sampleUV,z);
    vec3 q=offset*axes;
    vec3 extent=vec3(bx.w,by.w,bz.w);
    vec3 distanceInBox=abs(q)/(extent+(equipment?.003:.006));
    if(any(greaterThan(distanceInBox,vec3(1.0)))) discard;
    vec3 old=mat3(px.xyz,py.xyz,pz.xyz)*q+(vec3(px.w,py.w,pz.w)-origin);
    // A negative tag supplies missing scene depth for late-drawn surfaces.
    result=vec4(old-offset,wrist ? -z : z);
    // A small rigid item fits inside a much larger torso/bone proxy. Do
    // not let the score of the torso win on the item's visible surface.
    float score=dot(distanceInBox,distanceInBox)/3.0;
    gl_FragDepth=wrist ? .1*z/(1.0+z) :
        (equipment ? .11+.27*score : .4+.59*score);
}
)GLSL";

// The same pass handles immutable rig meshes and dynamic strap triangles.
// Motion is perspective-correctly interpolated across their visible surfaces.
inline constexpr char surfaceVertex[]=R"GLSL(#version 300 es
precision highp float;
layout(location=0) in vec3 point;
layout(location=1) in vec3 oldPoint;
uniform mat4 view,model,oldModel;
uniform vec4 lens;
uniform vec2 planes;
uniform float unitScale;
uniform int strap;
out vec3 displacement;
void main(){
    vec4 local=vec4(point*unitScale,1.0);
    vec3 w=strap!=0 ? point : (model*local).xyz;
    displacement=strap!=0 ? oldPoint-point : ((oldModel-model)*local).xyz;
    vec3 c=(view*vec4(w,1.0)).xyz;
    float z=planes.y*(c.z-planes.x)/(planes.y-planes.x);
    gl_Position=vec4(c.xy*lens.xy+c.z*lens.zw,2.0*z-c.z,c.z);
}
)GLSL";

inline constexpr char surfaceFragment[]=R"GLSL(
in vec3 displacement;
uniform highp int strap;
void main(){
    float z=1.0/gl_FragCoord.w;
    vec2 at=gl_FragCoord.xy*invMotionSize+jitter;
    float seen=sceneZ(at);
    // Account for depth variation across one color pixel at grazing angles.
    vec2 footprint=1.0/(vec2(textureSize(posTex,0).xy)*invMotionSize);
    vec2 gradient=vec2(dFdx(gl_FragCoord.w),dFdy(gl_FragCoord.w))*footprint;
    vec2 remainder=fract(at*vec2(textureSize(posTex,0).xy));
    float reciprocal=gl_FragCoord.w+dot(gradient,vec2(.5)-remainder);
    float slope=dot(abs(gradient),vec2(z*z));
    bool wrist=strap==3;
    bool late=strap==1 || wrist;
    float tolerance=hardwareDepth!=0 ? (strap==1 ? max(.00006,z*.00018) : max(.00018,z*.0004)) : .03;
    float dz=(1.0-seen*reciprocal)*z;
    bool agrees=seen>=planes.x && abs(dz)<=tolerance;
    bool occluded=seen>=planes.x && dz>tolerance;
    // A late layer must not overwrite a closer visible fingertip.
    // Opaque bands and the watch also wrote scene depth. At a bevel the
    // colour texel can lie on a different triangle. Do not extrapolate its
    // slope through the rim and reject the visible surface as self-occluded.
    if(strap==1 && occluded)discard;
    if((!agrees && !late) || (wrist && seen>=planes.x && seen<z-.0008)){
        vec2 halfTexel=.5/vec2(textureSize(posTex,0).xy);
        vec2 diag=halfTexel*vec2(1.,-1.);
        vec4 taps=vec4(sceneZ(at-halfTexel),sceneZ(at+halfTexel),sceneZ(at-diag),sceneZ(at+diag));
        if(wrist){
            if(all(greaterThanEqual(taps,vec4(planes.x))) && all(lessThan(taps,vec4(z-.0008))))discard;
        }else if(occluded){
            vec4 close=1.-step(vec4(max(.00012,seen*.0003)),abs(taps-seen));
            if(dot(close,vec4(1.))>=2. || all(lessThan(taps,vec4(z-tolerance))))discard;
        }
        if(!wrist && all(greaterThan(abs(taps-z),vec4(max(.0015,tolerance)+min(.02,slope)))))discard;
    }
    // Pack measured wrist depth below the near plane. A power of two
    // preserves all FP16 mantissa bits and keeps glass on its own path.
    bool measured=wrist && z<planes.x*60.0 && seen>=planes.x && abs(z-seen)<.004;
    result=vec4(displacement,measured ? -z/64.0 : (late ? -z : z));
    // Resolve intersecting mesh layers ahead of the proxy scores.
    // At a subpixel boundary the coarse mesh may cover two moving objects.
    // Prefer a triangle supported by the displayed scene texel. Keep a
    // conservative hit if no such triangle covers this motion sample.
    float priority=(agrees || late) ? 0.0 : .05;
    gl_FragDepth=priority+.05*z/(.33+z);
}
)GLSL";

// Match deffer_detail_w_flat.vs. Only full-size, near wave instances
// reach this pass. The original mesh contains a signed, quantized height.
inline constexpr char grassVertex[]=R"GLSL(#version 300 es
precision highp float;
layout(location=0) in vec3 position;
layout(location=1) in float height;
layout(location=2) in vec4 row0;
layout(location=3) in vec4 row1;
layout(location=4) in vec4 row2;
uniform mat4 view;
uniform vec4 lens,wave,oldWave,directions;
uniform vec2 planes;
uniform float quant;
out vec2 bend;
void main(){
    vec4 local=vec4(position,1.0);
    vec3 p=vec3(dot(row0,local),dot(row1,local),dot(row2,local));
    vec2 phase=vec2(dot(vec4(p,1.),wave),dot(vec4(p,1.),oldWave));
    vec2 cycle=2.8284271*fract(phase)-1.4142136;
    vec2 swing=(cycle*cycle-1.)*((p.y-row1.w)*height*quant);
    vec2 now=directions.xy*swing.x;
    bend=directions.zw*swing.y-now;
    p.xz+=now;
    vec3 c=(view*vec4(p,1.0)).xyz;
    float z=planes.y*(c.z-planes.x)/(planes.y-planes.x);
    gl_Position=vec4(c.xy*lens.xy+c.z*lens.zw,2.0*z-c.z,c.z);
}
)GLSL";

inline constexpr char grassFragment[]=R"GLSL(
in vec2 bend;
void main(){
    vec2 at=gl_FragCoord.xy*invMotionSize+jitter;
    vec2 size=vec2(textureSize(posTex,0).xy);
    // Inverse Z is affine across a projected triangle. Evaluate it at the
    // actual scene texel center; never fill a hole in alpha-tested grass.
    vec2 stepToCenter=(.5-fract(at*size))/(invMotionSize*size);
    vec2 slope=vec2(dFdx(gl_FragCoord.w),dFdy(gl_FragCoord.w));
    float reciprocal=gl_FragCoord.w+dot(slope,stepToCenter);
    float seen=sceneZ(at);
    if(!(seen>=planes.x && abs(seen*reciprocal-1.0)<.0003+.0005/seen))discard;
    // Wind has no vertical displacement. Keep Z in that spare lane and
    // leave the coverage tag empty so a neighbouring hole cannot borrow it.
    result=vec4(bend.x,seen,bend.y,0.0);
    // Real meshes win, but a depth-confirmed grass texel wins against
    // an expanded bone box from an adjacent finger.
    gl_FragDepth=.105;
}
)GLSL";

inline constexpr char reprojection[]=R"GLSL(
uniform mat4 previous,eyeToOld;
uniform vec4 oldLens;
uniform vec2 oldPlanes;
uniform sampler2D objects;
bool measuredWrist(float w){return w<0.0 && w>-.96875*planes.x;}
vec4 centerMotion(vec2 st){
    vec4 v=textureLod(objects,st,0.0);
    if(measuredWrist(v.w))v.w*=64.0;
    if(v.w==0.0 && v.y>0.0)v=vec4(v.x,0.0,v.z,v.y);
    return v;
}
float depth01(float z,vec2 nf){
    return clamp(nf.y*(z-nf.x)/((nf.y-nf.x)*z),0.0,1.0);
}
// At infinity only the relative rotation and the two eye projections matter.
vec3 oldSky(vec2 at){
    vec2 ray=(at*2.0-1.0-lens.zw)/lens.xy;
    vec3 dir=mat3(eyeToOld)*vec3(ray,1.0);
    return vec3(dir.xy/max(dir.z,.001)*oldLens.xy+oldLens.zw,dir.z*oldPlanes.y);
}
vec3 projectOld(vec2 at,float z,vec4 delta,out bool dynamicPoint){
    vec3 p=(eyeToOld*vec4(eyePoint(at,z),1.0)).xyz;
    dynamicPoint=delta.w!=0.0 && abs(abs(delta.w)-z)<max(.015,z*.025);
    if(dynamicPoint) p+=mat3(previous)*delta.xyz;
    return vec3(p.xy/max(p.z,.001)*oldLens.xy+oldLens.zw,p.z);
}
)GLSL";

inline constexpr char warpFragment[]=R"GLSL(
// One vector texel spans several scene pixels. A fingertip can contribute
// depth without any triangle covering the sample center. Borrow motion only
// from a neighbour on the same near surface, never from the distant grass.
void candidate(vec4 value,float z,bool wristEdge,inout float best,inout vec4 hit){
    // Require a visible center depth for a wrist edge. Never borrow glass
    // or expand a wrist silhouette into a dilated background sample.
    if(wristEdge && measuredWrist(value.w))value.w*=-64.0;
    float err=abs(value.w-z);
    if(value.w>0.0 && err<best){best=err;hit=value;}
}
uniform int hasObjects,valid;
vec4 matchMotion(vec2 st,float z,bool supported,bool wristEdge){
    float best=supported ? max(.00065,z*.0018) : max(.004,.012*z);
    vec4 hit=vec4(0.0);
    candidate(textureLodOffset(objects,st,0.0,ivec2(-1,0)),z,wristEdge,best,hit);
    candidate(textureLodOffset(objects,st,0.0,ivec2( 1,0)),z,wristEdge,best,hit);
    candidate(textureLodOffset(objects,st,0.0,ivec2(0,-1)),z,wristEdge,best,hit);
    candidate(textureLodOffset(objects,st,0.0,ivec2(0, 1)),z,wristEdge,best,hit);
    if(best>.003){
        candidate(textureLodOffset(objects,st,0.0,ivec2(-1,-1)),z,wristEdge,best,hit);
        candidate(textureLodOffset(objects,st,0.0,ivec2( 1,-1)),z,wristEdge,best,hit);
        candidate(textureLodOffset(objects,st,0.0,ivec2(-1, 1)),z,wristEdge,best,hit);
        candidate(textureLodOffset(objects,st,0.0,ivec2( 1, 1)),z,wristEdge,best,hit);
    }
    return hit;
}
void main(){
    vec2 at=gl_FragCoord.xy*invMotionSize;
    bool mixedDepth,supported;
    float centerZ;
    result=vec4(0.0);
    if(valid==0){
        // A skipped extrapolation still owns fresh, paired swapchain images.
        float current=sceneZ(at+jitter);
        gl_FragDepth=current>=planes.x ? depth01(current,planes) : 1.0;
        return;
    }
    vec4 delta=centerMotion(at);
    float z;
    if(delta.w!=0.0){
        // Keep a visible center hit together with its own depth. A closer
        // object in an adjacent pixel alone is not evidence of occlusion.
        z=abs(delta.w);
        float seen=sceneZ(at+jitter);
        if(delta.w>0.0){
            float error=abs(z-seen);
            if(error<.001*z)z=seen;
            else if(seen>=planes.x && seen<1.6 && error>max(.004,.012*z)){
                // Another face occupies the visible colour sample. Require
                // independent, local support before changing both Z and flow.
                vec4 neighbor=matchMotion(at,seen,false,false);
                if(neighbor.w>0.0){delta=neighbor;z=seen;}
            }
        }
    }else{
        z=motionZ(at+jitter,mixedDepth,centerZ,supported);
        if(hasObjects!=0 && mixedDepth && z>=planes.x && z<1.6){
            delta=matchMotion(at,z,supported && z==centerZ,z==centerZ);
            // Do not dilate depth without motion across a moving silhouette.
            if(delta.w==0.0) z=centerZ;
        }
    }
    bool sky=!(z>=planes.x && z<planes.y);
    bool dyn=false;
    vec3 p=sky?oldSky(at):projectOld(at,z,delta,dyn);
    float d=sky?1.0:depth01(z,planes);
    gl_FragDepth=d;
    if(p.z>oldPlanes.x && all(lessThan(abs(p.xy),vec2(2.0))))
        result.xyz=vec3(at*2.0-1.0-p.xy,sky?0.0:2.0*(d-depth01(p.z,oldPlanes)));
}
)GLSL";

inline constexpr char taaFragment[]=R"GLSL(
uniform sampler2DArray colorTex;
uniform sampler2D history;
uniform int valid;
float temporalZ(vec2 at){
#ifdef COPVR_STABLE
    // Native, unjittered pixel centers. Unit 1 uses NEAREST and CLAMP_TO_EDGE,
    // so hardware can address the five depth taps without integer conversion.
    return decodeSceneZ(textureLod(posTex,vec3(at,float(eye)),0.0));
#else
    return sceneZ(at);
#endif
}
float encodeZ(float z){return clamp(log2(z*32.0)/16.0,.001,.965);}
void main(){
    vec2 st=uv+jitter;
    vec2 texel=1.0/vec2(textureSize(colorTex,0).xy);
    vec3 cur=texture(colorTex,vec3(st,float(eye))).rgb;
    vec4 delta=centerMotion(uv);
    float z=temporalZ(st);
    // Keep changing OLED digits out of the color history.
    if(delta.w<0.0 && (!(z>=planes.x) || z>=-delta.w-.004)){
        result=vec4(cur,encodeZ(-delta.w));
        return;
    }
    bool background=!(z>=planes.x && z<=planes.y);
    // The opaque projection layer ignores alpha. Store log Z for rejection.
    result=vec4(cur,background ? 0.0 : encodeZ(z));
    if(valid==0) return;
    // A subpixel cable may disappear entirely for one phase over the sky.
    // Reproject both sides of a static silhouette at the foreground speed.
    // This also stops the holes of a moving grid from using the wall's flow.
    bool dyn=false,wire=false,edge=false;
    float depth=z;
    if(!background){
        vec4 taps=vec4(temporalZ(st+vec2(texel.x,0)),temporalZ(st-vec2(texel.x,0)),
                       temporalZ(st+vec2(0,texel.y)),temporalZ(st-vec2(0,texel.y)));
        taps=mix(vec4(planes.y),taps,greaterThanEqual(taps,vec4(planes.x)));
        float limit=z+max(.04,z*.12);
        wire=min(taps.x,taps.y)>limit || min(taps.z,taps.w)>limit;
#ifdef COPVR_STABLE
        float front=min(min(taps.x,taps.y),min(taps.z,taps.w));
        float back=max(max(taps.x,taps.y),max(taps.z,taps.w));
        if(front+max(.04,front*.12)<z && front>.45 && delta.w==0.0)depth=front;
        edge=depth!=z || back>limit;
#endif
    }
    vec3 p=background?oldSky(uv):projectOld(uv,depth,delta,dyn);
    vec2 prevUV=p.xy*.5+.5;
    if(!(p.z>oldPlanes.x) || any(greaterThan(abs(p.xy),vec2(.998)))) return;
    vec4 old=textureLod(history,prevUV,0.0);
    float speed=length((prevUV-uv)/texel);
    ivec2 pixel=ivec2(prevUV*vec2(textureSize(history,0)));
    vec4 nearest=texelFetch(history,pixel,0);
    float tag=nearest.a;
    bool retained=tag>.979;
    // Do not mix a distant grass pixel into a newly visible hand or sleeve.
    if(dyn && (retained || wire || edge))return;
#ifdef COPVR_STABLE
    // Reject history across a near occluder, including the hand-to-grass
    // transition. The nearest alpha here still carries the old log depth.
    if(!background && depth<.45 && (retained || wire || edge))return;
    if((wire || edge) && tag>.001 && tag<encodeZ(.85) && tag<encodeZ(p.z)-.012)return;
#endif
    if(!dyn && (wire || retained)){
        if(wire) result.a=speed>2.0 ? .982 : .996;
        else if(tag>.984 && speed<4.0) result.a=tag-1.0/255.0;
        float thinWeight=mix(.84,.12,smoothstep(.6,6.0,speed));
#ifdef COPVR_STABLE
        thinWeight=mix(.54,.18,smoothstep(.25,5.0,speed));
        if(!edge && retained)thinWeight*=.48;
#endif
        result.rgb=mix(cur,old.rgb,thinWeight);
        return;
    }
    if(background){
        if(tag<.01 && old.a<.01)result.rgb=mix(cur,old.rgb,min(.55,mix(.84,.12,smoothstep(.6,6.0,speed))));
        return;
    }
    // Bilinear alpha crosses depth boundaries. Test the nearest surface too.
    if(!edge && abs(old.a-encodeZ(p.z))>.0055){
        if(abs(nearest.a-encodeZ(p.z))>.0055) return;
        old=nearest;
    }
    vec3 a=textureLod(colorTex,vec3(st+vec2(texel.x,0),float(eye)),0.0).rgb;
    vec3 b=textureLod(colorTex,vec3(st-vec2(texel.x,0),float(eye)),0.0).rgb;
    vec3 c=textureLod(colorTex,vec3(st+vec2(0,texel.y),float(eye)),0.0).rgb;
    vec3 d=textureLod(colorTex,vec3(st-vec2(0,texel.y),float(eye)),0.0).rgb;
    vec3 lo=min(cur,min(min(a,b),min(c,d)));
    vec3 hi=max(cur,max(max(a,b),max(c,d)));
    vec3 pad=.009+.035*(hi-lo);
    vec3 safe=clamp(old.rgb,lo-pad,hi+pad);
    float contrast=dot(abs(cur-safe),vec3(.299,.587,.114));
    float weight=mix(.80,.17,smoothstep(.5,7.0,speed));
    weight*=1.0-.5*smoothstep(.08,.38,contrast);
    if(dyn || z<1.2) weight=min(weight,mix(.45,.08,smoothstep(.15,1.5,speed)));
    if(edge && !dyn)weight=mix(.50,.12,smoothstep(.15,5.0,speed));
    result.rgb=mix(cur,safe,weight);
}
)GLSL";
}
