#include "platform.hpp"
#include "_startdx.hpp"
#include "materials/material11.hpp"

#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <mojoshader.h>

#include <algorithm>
#include <array>
#include <vector>

#include "player_graphics.inl"

extern sInt DebugTexMem;

namespace
{
  struct Texture
  {
    GLuint Name = 0, Framebuffer = 0, DepthStencil = 0;
  };
  struct Geometry
  {
    GLuint Vertices = 0, Indices = 0;
    int Dirty = sGEO_VERTEX|sGEO_INDEX;
    std::vector<float> VertexData;
    std::vector<sU32> IndexData;
  };
  struct Setup
  {
    std::vector<sU32> States;
    MOJOSHADER_glShader *Vertex = nullptr, *Pixel = nullptr;
    int References = 0;
  };

  struct Attribute
  {
    int Offset, Count;
    MOJOSHADER_usage Usage;
    int Index = 0;
    bool Packed = false;
  };

  const std::array<Attribute,3> Standard = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,3,MOJOSHADER_USAGE_NORMAL},{24,2,MOJOSHADER_USAGE_TEXCOORD}}};
  const std::array<Attribute,4> Double = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,4,MOJOSHADER_USAGE_COLOR,0,true},
    {16,2,MOJOSHADER_USAGE_TEXCOORD},{24,2,MOJOSHADER_USAGE_TEXCOORD,1}}};
  const std::array<Attribute,7> TSpace = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,3,MOJOSHADER_USAGE_NORMAL},
    {24,4,MOJOSHADER_USAGE_COLOR,0,true},{28,4,MOJOSHADER_USAGE_COLOR,1,true},{32,2,MOJOSHADER_USAGE_TEXCOORD},
    {40,3,MOJOSHADER_USAGE_TANGENT},{52,3,MOJOSHADER_USAGE_BINORMAL}}};
  const std::array<Attribute,2> Compact = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,4,MOJOSHADER_USAGE_COLOR,0,true}}};
  const std::array<Attribute,1> XYZW = {{{0,4,MOJOSHADER_USAGE_POSITION}}};
  const std::array<Attribute,5> TSpace3 = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,4,MOJOSHADER_USAGE_NORMAL,0,true},
    {16,4,MOJOSHADER_USAGE_TANGENT,0,true},{20,4,MOJOSHADER_USAGE_COLOR,0,true},{24,2,MOJOSHADER_USAGE_TEXCOORD}}};
  const std::array<Attribute,5> TSpace3Big = {{{0,3,MOJOSHADER_USAGE_POSITION},{12,3,MOJOSHADER_USAGE_NORMAL},
    {24,3,MOJOSHADER_USAGE_TANGENT},{36,4,MOJOSHADER_USAGE_COLOR,0,true},{40,2,MOJOSHADER_USAGE_TEXCOORD}}};

  std::array<Texture,MAX_TEXTURE> Textures;
  std::array<Geometry,MAX_GEOHANDLE> GeometryBuffers;
  std::array<Setup,MAX_SETUPS> Materials;
  int BoundSetup = -1;
  GLuint Normalizer,Attenuation,WhiteTexture;
  MOJOSHADER_glContext *ShaderContext;
  sRect Scissor;
  bool RenderTargetBound;
  int TargetHeight;
  int TextureCount;

  void *GetGLProc(const char *name,void *)
  {
    return SDL_GL_GetProcAddress(name);
  }

  GLenum Comparison(sU32 value)
  {
    constexpr GLenum modes[] = {GL_ALWAYS,GL_NEVER,GL_LESS,GL_EQUAL,GL_LEQUAL,GL_GREATER,GL_NOTEQUAL,GL_GEQUAL,GL_ALWAYS};
    return value<std::size(modes) ? modes[value] : GL_ALWAYS;
  }

  GLenum Blend(sU32 value)
  {
    constexpr GLenum modes[] = {GL_ONE,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,
      GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,GL_DST_COLOR,
      GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};
    return value<std::size(modes) ? modes[value] : GL_ONE;
  }

  GLenum BlendEquation(sU32 value)
  {
    constexpr GLenum modes[] = {GL_FUNC_ADD,GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT,GL_MIN,GL_MAX};
    return value<std::size(modes) ? modes[value] : GL_FUNC_ADD;
  }

  GLenum StencilOp(sU32 value)
  {
    constexpr GLenum modes[] = {GL_KEEP,GL_KEEP,GL_ZERO,GL_REPLACE,GL_INCR,GL_DECR,GL_INVERT,GL_INCR_WRAP,GL_DECR_WRAP};
    return value<std::size(modes) ? modes[value] : GL_KEEP;
  }

  void Enable(GLenum feature,bool value)
  {
    if(value) glEnable(feature);
    else glDisable(feature);
  }

  void SetColorMask(sU32 state)
  {
    glColorMask((state&1)!=0,(state&2)!=0,(state&4)!=0,(state&8)!=0);
  }

  void ApplyRenderStates()
  {
    const auto *state = sSystem->CurrentStates;
    Enable(GL_DEPTH_TEST,state[sD3DRS_ZENABLE]);
    glDepthMask(state[sD3DRS_ZWRITEENABLE]!=0);
    glDepthFunc(Comparison(state[sD3DRS_ZFUNC]));
    Enable(GL_CULL_FACE,state[sD3DRS_CULLMODE]!=sD3DCULL_NONE);
    // D3D uses clockwise front faces. MojoShader flips Y for texture targets.
    glFrontFace(RenderTargetBound ? GL_CCW : GL_CW);
    glCullFace(state[sD3DRS_CULLMODE]==sD3DCULL_CCW ? GL_BACK : GL_FRONT);
    glPolygonMode(GL_FRONT_AND_BACK,state[sD3DRS_FILLMODE]==sD3DFILL_WIREFRAME ? GL_LINE : GL_FILL);
    Enable(GL_BLEND,state[sD3DRS_ALPHABLENDENABLE]);
    glBlendEquation(BlendEquation(state[sD3DRS_BLENDOP]));
    glBlendFunc(Blend(state[sD3DRS_SRCBLEND]),Blend(state[sD3DRS_DESTBLEND]));
    Enable(GL_ALPHA_TEST,state[sD3DRS_ALPHATESTENABLE]);
    glAlphaFunc(Comparison(state[sD3DRS_ALPHAFUNC]),(state[sD3DRS_ALPHAREF]&255)/255.0f);
    SetColorMask(state[sD3DRS_COLORWRITEENABLE]);
    float slope,bias;
    std::memcpy(&slope,&state[sD3DRS_SLOPESCALEDEPTHBIAS],sizeof(slope));
    std::memcpy(&bias,&state[sD3DRS_DEPTHBIAS],sizeof(bias));
    Enable(GL_POLYGON_OFFSET_FILL,slope!=0 || bias!=0);
    if(slope!=0 || bias!=0)
      glPolygonOffset(slope,bias*16777216.0f);

    Enable(GL_STENCIL_TEST,state[sD3DRS_STENCILENABLE]);
    glStencilMask(state[sD3DRS_STENCILWRITEMASK]);
    const bool twoSided = state[sD3DRS_TWOSIDEDSTENCILMODE]!=0;
    glStencilFuncSeparate(GL_FRONT,Comparison(state[sD3DRS_STENCILFUNC]),state[sD3DRS_STENCILREF],state[sD3DRS_STENCILMASK]);
    glStencilFuncSeparate(GL_BACK,Comparison(state[twoSided ? sD3DRS_CCW_STENCILFUNC : sD3DRS_STENCILFUNC]),
      state[sD3DRS_STENCILREF],state[sD3DRS_STENCILMASK]);
    glStencilOpSeparate(GL_FRONT,StencilOp(state[sD3DRS_STENCILFAIL]),StencilOp(state[sD3DRS_STENCILZFAIL]),StencilOp(state[sD3DRS_STENCILPASS]));
    glStencilOpSeparate(GL_BACK,StencilOp(state[twoSided ? sD3DRS_CCW_STENCILFAIL : sD3DRS_STENCILFAIL]),
      StencilOp(state[twoSided ? sD3DRS_CCW_STENCILZFAIL : sD3DRS_STENCILZFAIL]),
      StencilOp(state[twoSided ? sD3DRS_CCW_STENCILPASS : sD3DRS_STENCILPASS]));

    Enable(GL_SCISSOR_TEST,state[sD3DRS_SCISSORTESTENABLE]);
    if(state[sD3DRS_SCISSORTESTENABLE])
      glScissor(Scissor.x0,RenderTargetBound ? Scissor.y0 : TargetHeight-Scissor.y1,
        std::max(0,Scissor.XSize()),std::max(0,Scissor.YSize()));
  }

  GLuint Framebuffer(int handle)
  {
    if(handle<0)
      return 0;
    auto &texture = Textures.at(handle);
    if(!texture.Framebuffer)
    {
      int width,height;
      sSystem->GetTextureSize(handle,width,height);
      glGenFramebuffersEXT(1,&texture.Framebuffer);
      glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,texture.Framebuffer);
      glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT,GL_COLOR_ATTACHMENT0_EXT,GL_TEXTURE_2D,texture.Name,0);
      glGenRenderbuffersEXT(1,&texture.DepthStencil);
      glBindRenderbufferEXT(GL_RENDERBUFFER_EXT,texture.DepthStencil);
      glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT,GL_DEPTH24_STENCIL8_EXT,width,height);
      glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT,GL_DEPTH_ATTACHMENT_EXT,GL_RENDERBUFFER_EXT,texture.DepthStencil);
      glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT,GL_STENCIL_ATTACHMENT_EXT,GL_RENDERBUFFER_EXT,texture.DepthStencil);
      if(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)!=GL_FRAMEBUFFER_COMPLETE_EXT)
        sFatal("Could not create a %dx%d render target",width,height);
    }
    return texture.Framebuffer;
  }

  std::array<float,4> Color(sU32 argb)
  {
    return {((argb>>16)&255)/255.0f,((argb>>8)&255)/255.0f,(argb&255)/255.0f,(argb>>24)/255.0f};
  }

  GLenum Address(sU32 value)
  {
    switch(value)
    {
      case sD3DTADDRESS_MIRROR: return GL_MIRRORED_REPEAT;
      case sD3DTADDRESS_CLAMP: return GL_CLAMP_TO_EDGE;
      case sD3DTADDRESS_BORDER: return GL_CLAMP_TO_BORDER;
      default: return GL_REPEAT;
    }
  }

  void SetSampler(int stage,GLenum target,bool hasMips)
  {
    const auto *states = sSystem->CurrentStates;
    const auto wrapU = states[sD3DSAMP_ADDRESSU+(stage<<4)];
    const auto wrapV = states[sD3DSAMP_ADDRESSV+(stage<<4)];
    glTexParameteri(target,GL_TEXTURE_WRAP_S,Address(wrapU));
    glTexParameteri(target,GL_TEXTURE_WRAP_T,Address(wrapV));
    if(target==GL_TEXTURE_CUBE_MAP || target==GL_TEXTURE_3D)
      glTexParameteri(target,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
    const auto mag = states[sD3DSAMP_MAGFILTER+(stage<<4)];
    const auto min = states[sD3DSAMP_MINFILTER+(stage<<4)];
    const auto mip = states[sD3DSAMP_MIPFILTER+(stage<<4)];
    glTexParameteri(target,GL_TEXTURE_MAG_FILTER,mag==sD3DTEXF_POINT ? GL_NEAREST : GL_LINEAR);
    GLenum minFilter = min==sD3DTEXF_POINT ? GL_NEAREST : GL_LINEAR;
    if(hasMips && mip==sD3DTEXF_LINEAR)
      minFilter = minFilter==GL_NEAREST ? GL_NEAREST_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_LINEAR;
    else if(hasMips && mip==sD3DTEXF_POINT)
      minFilter = minFilter==GL_NEAREST ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST;
    glTexParameteri(target,GL_TEXTURE_MIN_FILTER,minFilter);
    const auto border = Color(states[sD3DSAMP_BORDERCOLOR+(stage<<4)]);
    glTexParameterfv(target,GL_TEXTURE_BORDER_COLOR,border.data());
  }

  void BindTextures(bool fixedPixel)
  {
    const auto *states = sSystem->CurrentStates;
    for(int stage=0;stage<TextureCount;stage++)
    {
      glActiveTexture(GL_TEXTURE0+stage);
      const int handle = sSystem->CurrentTextures[stage];
      glBindTexture(GL_TEXTURE_2D,handle>=0 ? Textures.at(handle).Name : WhiteTexture);
      if(handle==-2)
      {
        glBindTexture(GL_TEXTURE_CUBE_MAP,Normalizer);
        SetSampler(stage,GL_TEXTURE_CUBE_MAP,false);
      }
      else if(handle==-3)
      {
        glBindTexture(GL_TEXTURE_3D,Attenuation);
        SetSampler(stage,GL_TEXTURE_3D,false);
      }
      else
        SetSampler(stage,GL_TEXTURE_2D,handle>=0 && sSystem->Textures[handle].MipLevels>1);
      Enable(GL_TEXTURE_2D,fixedPixel && handle>=0 && stage==0);
      if(fixedPixel && stage==0)
      {
        const auto factor = Color(states[sD3DRS_TEXTUREFACTOR]);
        glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_COMBINE);
        glTexEnvi(GL_TEXTURE_ENV,GL_COMBINE_RGB,GL_MODULATE);
        glTexEnvi(GL_TEXTURE_ENV,GL_SOURCE0_RGB,GL_TEXTURE);
        glTexEnvi(GL_TEXTURE_ENV,GL_SOURCE1_RGB,
          states[sD3DTSS_COLORARG2]==sD3DTA_TFACTOR ? GL_CONSTANT : GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV,GL_COMBINE_ALPHA,GL_REPLACE);
        glTexEnvi(GL_TEXTURE_ENV,GL_SOURCE0_ALPHA,GL_TEXTURE);
        glTexEnvfv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_COLOR,factor.data());
      }
    }
    glActiveTexture(GL_TEXTURE0);
  }

  MOJOSHADER_glShader *Compile(const sU32 *code,const MOJOSHADER_samplerMap *samplers=nullptr,int samplerCount=0)
  {
    if(!code)
      return nullptr;
    auto *shader = MOJOSHADER_glCompileShader(reinterpret_cast<const unsigned char *>(code),0,nullptr,0,samplers,samplerCount);
    if(!shader)
      sFatal("Shader translation failed (shader %08x): %s",code[0],MOJOSHADER_glGetError());
    return shader;
  }

  template<std::size_t N>
  void SetAttributes(const std::array<Attribute,N> &attributes,int stride)
  {
    for(const auto &attribute : attributes)
      MOJOSHADER_glSetVertexAttribute(attribute.Usage,attribute.Index,attribute.Packed ? GL_BGRA : attribute.Count,
        attribute.Packed ? MOJOSHADER_ATTRIBUTE_UBYTE : MOJOSHADER_ATTRIBUTE_FLOAT,attribute.Packed,stride,
        reinterpret_cast<const void *>(std::uintptr_t(attribute.Offset)));
  }

  void DeleteTexture(Texture &texture)
  {
    if(texture.DepthStencil) glDeleteRenderbuffersEXT(1,&texture.DepthStencil);
    if(texture.Framebuffer) glDeleteFramebuffersEXT(1,&texture.Framebuffer);
    if(texture.Name) glDeleteTextures(1,&texture.Name);
    texture = {};
  }

  void DeleteGeometry(Geometry &geometry)
  {
    if(geometry.Vertices) glDeleteBuffers(1,&geometry.Vertices);
    if(geometry.Indices) glDeleteBuffers(1,&geometry.Indices);
    geometry = {};
  }

  void DeleteSetup(Setup &setup)
  {
    if(setup.Vertex) MOJOSHADER_glDeleteShader(setup.Vertex);
    if(setup.Pixel) MOJOSHADER_glDeleteShader(setup.Pixel);
    setup = {};
  }

  void MakeLightTextures()
  {
    constexpr int size = 64;
    std::vector<sU8> pixels(size*size*4);
    sVector faces[6][2] = {{{0,0,-1},{0,1,0}},{{0,0,1},{0,1,0}},{{1,0,0},{0,0,-1}},
      {{1,0,0},{0,0,1}},{{1,0,0},{0,1,0}},{{-1,0,0},{0,1,0}}};
    glGenTextures(1,&Normalizer);
    glBindTexture(GL_TEXTURE_CUBE_MAP,Normalizer);
    for(int face=0;face<6;face++)
    {
      const float mid = (size-1)*0.5f;
      for(int y=0;y<size;y++)
        for(int x=0;x<size;x++)
        {
          sVector v;
          v.Cross3(faces[face][0],faces[face][1]);
          v.Scale3(mid);
          v.AddScale3(faces[face][0],x-mid);
          v.AddScale3(faces[face][1],mid-y);
          v.Unit3();
          const auto pixel = (y*size+x)*4;
          pixels[pixel] = sFtol(128.0f+127*v.x);
          pixels[pixel+1] = sFtol(128.0f+127*v.y);
          pixels[pixel+2] = sFtol(128.0f+127*v.z);
          pixels[pixel+3] = 0;
        }
      glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,0,GL_RGBA8,size,size,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    }
    constexpr int edge = 32;
    pixels.resize(edge*edge*edge*4);
    for(int z=0;z<edge;z++)
      for(int y=0;y<edge;y++)
        for(int x=0;x<edge;x++)
        {
          const float dx = (x-edge/2)*2.0f/(edge-2);
          const float dy = (y-edge/2)*2.0f/(edge-2);
          const float dz = (z-edge/2)*2.0f/(edge-2);
          const sU8 intensity = sFtol(std::max(0.0f,1.0f-dx*dx-dy*dy-dz*dz)*255);
          std::fill_n(pixels.data()+4*((z*edge+y)*edge+x),4,intensity);
        }
    glGenTextures(1,&Attenuation);
    glBindTexture(GL_TEXTURE_3D,Attenuation);
    glTexImage3D(GL_TEXTURE_3D,0,GL_RGBA8,edge,edge,edge,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
  }
}

void macos::InitRenderer()
{
  ShaderContext = MOJOSHADER_glCreateContext("glsl120",GetGLProc,nullptr,nullptr,nullptr,nullptr);
  if(!ShaderContext)
    sFatal("Could not initialize the shader translator: %s",MOJOSHADER_glGetError());
  MOJOSHADER_glMakeContextCurrent(ShaderContext);

  const sU32 white = ~0u;
  glGenTextures(1,&WhiteTexture);
  glBindTexture(GL_TEXTURE_2D,WhiteTexture);
  glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&white);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
  MakeLightTextures();
  // The player reserves texture zero for passes that have no image.
  sU16 dummy[4*4*4] = {};
  sSystem->AddTexture(4,4,sTF_A8R8G8B8,dummy,1);

  std::fill_n(sSystem->CurrentTextures,MAX_TEXSTAGE,-1);
  sSystem->CurrentStates[sD3DRS_COLORWRITEENABLE] = 15;
  sSystem->CurrentStates[sD3DRS_STENCILMASK] = ~0u;
  sSystem->CurrentStates[sD3DRS_STENCILWRITEMASK] = ~0u;
  sSystem->CurrentStates[sD3DRS_CULLMODE] = sD3DCULL_CCW;
  sSystem->GpuMask = sGPU_TWOSIDESTENCIL;
  sViewport viewport;
  viewport.Init();
  sSystem->SetViewport(viewport);
}

void macos::ExitRenderer()
{
  MOJOSHADER_glBindShaders(nullptr,nullptr);
  for(auto &setup : Materials) DeleteSetup(setup);
  for(auto &texture : Textures) DeleteTexture(texture);
  for(auto &geometry : GeometryBuffers) DeleteGeometry(geometry);
  glDeleteTextures(1,&WhiteTexture);
  glDeleteTextures(1,&Normalizer);
  glDeleteTextures(1,&Attenuation);
  MOJOSHADER_glDestroyContext(ShaderContext);
}

sBool sSystem_::GetScreenInfo(sInt i,sScreenInfo &info)
{
  info = {};
  if(i!=0)
    return sFALSE;
  info.XSize = Screen[0].XSize;
  info.YSize = Screen[0].YSize;
  info.ShaderLevel = sPS_20;
  info.PixelRatio = 1.0f;
  return sTRUE;
}

void sSystem_::InitScreens()
{
  SDL_SetWindowSize(macos::Window,ConfigX,ConfigY);
  Screen[0].XSize = ConfigX;
  Screen[0].YSize = ConfigY;
}

void sSystem_::SetViewport(const sViewport &viewport)
{
  CurrentViewport = viewport;
  const auto &window = viewport.Window;
  ViewportX = window.XSize();
  ViewportY = window.YSize();
  TargetHeight = Screen[0].YSize;
  RenderTargetBound = viewport.RenderTarget>=0;
  if(RenderTargetBound)
  {
    int width;
    GetTextureSize(viewport.RenderTarget,width,TargetHeight);
  }
  glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,Framebuffer(viewport.RenderTarget));
  glViewport(window.x0,RenderTargetBound ? window.y0 : TargetHeight-window.y1,ViewportX,ViewportY);
  SetScissor(nullptr);
}

void sSystem_::Clear(sU32 flags,sU32 argb)
{
  GLbitfield buffers = 0;
  if(flags&sVCF_COLOR)
  {
    const auto color = Color(argb);
    glClearColor(color[0],color[1],color[2],color[3]);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    buffers |= GL_COLOR_BUFFER_BIT;
  }
  if(flags&sVCF_Z)
  {
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    buffers |= GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT;
  }
  if(flags&sVCF_STENCIL)
    buffers |= GL_STENCIL_BUFFER_BIT;
  if(buffers&GL_STENCIL_BUFFER_BIT)
  {
    glClearStencil(0);
    glStencilMask(~0u);
  }
  const auto &window = CurrentViewport.Window;
  glEnable(GL_SCISSOR_TEST);
  glScissor(window.x0,RenderTargetBound ? window.y0 : TargetHeight-window.y1,ViewportX,ViewportY);
  glClear(buffers);
  glDisable(GL_SCISSOR_TEST);
}

void sSystem_::SetScissor(const sFRect *rect)
{
  CurrentStates[sD3DRS_SCISSORTESTENABLE] = rect!=nullptr;
  if(!rect)
    return;
  const auto &window = CurrentViewport.Window;
  Scissor.Init(window.x0+(1.0f+rect->x0)*0.5f*ViewportX,
               window.y0+(1.0f-rect->y1)*0.5f*ViewportY,
               window.x0+(1.0f+rect->x1)*0.5f*ViewportX,
               window.y0+(1.0f-rect->y0)*0.5f*ViewportY);
}

void sSystem_::GrabScreen(sInt source,const sRect &window,sInt destination,sBool stretch)
{
  if(source==destination || destination<0)
    return;
  const GLuint src = Framebuffer(source);
  const GLuint dst = Framebuffer(destination);
  glDisable(GL_SCISSOR_TEST);
  glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT,src);
  glBindFramebufferEXT(GL_DRAW_FRAMEBUFFER_EXT,dst);
  const auto &texture = this->Textures[destination];
  const int width = stretch ? texture.XSize : std::min(texture.XSize,window.XSize());
  const int height = stretch ? texture.YSize : std::min(texture.YSize,window.YSize());
  const int sourceHeight = source>=0 ? this->Textures[source].YSize : Screen[0].YSize;
  const int y0 = source>=0 ? window.y0 : sourceHeight-window.y0;
  const int y1 = source>=0 ? window.y1 : sourceHeight-window.y1;
  glBlitFramebufferEXT(window.x0,y0,window.x1,y1,0,0,width,height,GL_COLOR_BUFFER_BIT,stretch ? GL_LINEAR : GL_NEAREST);
  glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,Framebuffer(CurrentViewport.RenderTarget));
}

sInt sSystem_::AddTexture(sInt xs,sInt ys,sInt format,sU16 *data,sInt mipcount,sInt threshold)
{
  if(xs==0 && !data)
  {
    xs = Screen[0].XSize;
    ys = Screen[0].YSize;
  }
  sVERIFY(xs>0 && ys>0);
  int handle = 0;
  while(handle<MAX_TEXTURE && this->Textures[handle].RefCount)
    handle++;
  if(handle==MAX_TEXTURE)
    sFatal("Out of texture handles");

  auto &info = this->Textures[handle];
  auto &texture = ::Textures[handle];
  info.XSize = xs;
  info.YSize = ys;
  info.RefCount = 1;
  info.Format = format;
  info.Flags = sTIF_ALLOCATED | (data ? 0 : sTIF_RENDERTARGET);
  const int maxMips = 1+static_cast<int>(std::log2(std::min(xs,ys)));
  info.MipLevels = data && (xs&(xs-1))==0 && (ys&(ys-1))==0
    ? (mipcount>0 ? std::min(maxMips,mipcount) : maxMips) : 1;
  glGenTextures(1,&texture.Name);
  glBindTexture(GL_TEXTURE_2D,texture.Name);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,info.MipLevels-1);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
  if(data)
    UpdateTexture(handle,data,threshold);
  else
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,xs,ys,0,GL_BGRA,GL_UNSIGNED_BYTE,nullptr);
  DebugTexMem += xs*ys*4;
  return handle;
}

sInt sSystem_::AddTexture(const sTexInfo &info)
{
  if(!info.Bitmap || (info.Flags&sTIF_RENDERTARGET))
    return AddTexture(info.XSize,info.YSize,info.Format,static_cast<sU16 *>(nullptr));
  std::vector<sU16> pixels(std::size_t(info.XSize)*info.YSize*4);
  for(std::size_t i=0;i<pixels.size()/4;i++)
  {
    const sU32 color = info.Bitmap->Data[i];
    for(int channel=0;channel<4;channel++)
    {
      const auto component = (color>>(8*channel))&255;
      pixels[4*i+channel] = (component<<7)|(component>>1);
    }
  }
  return AddTexture(info.XSize,info.YSize,info.Format,pixels.data());
}

void sSystem_::AddRefTexture(sInt handle)
{
  if(handle>=0)
  {
    sVERIFY(handle<MAX_TEXTURE && this->Textures[handle].RefCount>0);
    ++this->Textures[handle].RefCount;
  }
}

void sSystem_::RemTexture(sInt handle)
{
  if(handle>=0)
  {
    sVERIFY(handle<MAX_TEXTURE && this->Textures[handle].RefCount>0);
    if(--this->Textures[handle].RefCount==0)
    {
      DeleteTexture(::Textures[handle]);
      this->Textures[handle] = {};
    }
  }
}

void sSystem_::GetTextureSize(sInt handle,sInt &width,sInt &height)
{
  sVERIFY(handle>=0 && handle<MAX_TEXTURE && this->Textures[handle].RefCount);
  width = this->Textures[handle].XSize;
  height = this->Textures[handle].YSize;
}

void sSystem_::UpdateTexture(sInt handle,sU16 *data,sInt)
{
  const auto &info = this->Textures[handle];
  glBindTexture(GL_TEXTURE_2D,::Textures[handle].Name);
  const bool signedNormal = info.Format==sTF_Q8W8V8U8 || info.Format==sTF_A2W10V10U10;
  const std::size_t components = std::size_t(info.XSize)*info.YSize*4;
  if(signedNormal)
  {
    std::vector<float> pixels(components);
    for(std::size_t i=0;i<components;i+=4)
    {
      pixels[i] = std::max(-1.0f,((int(data[i+2])-0x4000)>>7)/127.0f);
      pixels[i+1] = std::max(-1.0f,((int(data[i+1])-0x4000)>>7)/127.0f);
      pixels[i+2] = std::max(-1.0f,((int(data[i])-0x4000)>>7)/127.0f);
      pixels[i+3] = std::max(-1.0f,((int(data[i+3])-0x4000)>>7)/127.0f);
    }
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F_ARB,info.XSize,info.YSize,0,GL_RGBA,GL_FLOAT,pixels.data());
  }
  else
  {
    std::vector<sU8> pixels(components);
    for(std::size_t i=0;i<components;i++)
      pixels[i] = info.Format==sTF_A8 && (i&3)!=3 ? 255 : (data[i]>>7);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,info.XSize,info.YSize,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels.data());
  }
  if(info.MipLevels>1)
    glGenerateMipmapEXT(GL_TEXTURE_2D);
}

void sSystem_::ReadTexture(sInt handle,sU16 *data)
{
  const auto &info = this->Textures[handle];
  std::vector<sU8> pixels(std::size_t(info.XSize)*info.YSize*4);
  glBindTexture(GL_TEXTURE_2D,::Textures[handle].Name);
  glGetTexImage(GL_TEXTURE_2D,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels.data());
  for(std::size_t i=0;i<pixels.size();i++)
    data[i] = (pixels[i]<<7)|(pixels[i]>>1);
}

sInt sSystem_::GeoAdd(sInt fvf,sInt primitive)
{
  constexpr int sizes[] = {0,32,32,64,16,16,32,48};
  sVERIFY(fvf>0 && fvf<std::size(sizes));
  for(int handle=1;handle<MAX_GEOHANDLE;handle++)
  {
    auto &info = GeoHandle[handle];
    if(!info.Mode)
    {
      info = {};
      info.Mode = primitive;
      info.FVF = fvf;
      info.VertexSize = sizes[fvf];
      return handle;
    }
  }
  sFatal("Out of geometry handles");
}

void sSystem_::GeoRem(sInt handle)
{
  DeleteGeometry(GeometryBuffers.at(handle));
  GeoHandle[handle] = {};
}

void sSystem_::GeoFlush()
{
  for(int handle=1;handle<MAX_GEOHANDLE;handle++)
    if(GeoHandle[handle].Mode)
      GeometryBuffers[handle].Dirty = sGEO_VERTEX|sGEO_INDEX;
}

void sSystem_::GeoFlush(sInt handle,sInt what) { GeometryBuffers.at(handle).Dirty |= what; }

void sSystem_::GeoBegin(sInt handle,sInt vertices,sInt indices,sF32 **vertexData,void **indexData,sInt update)
{
  auto &info = GeoHandle[handle];
  auto &buffer = GeometryBuffers.at(handle);
  info.Locked = update;
  if(update&sGEO_VERTEX)
  {
    info.Vertex.Count = vertices;
    buffer.VertexData.resize(std::size_t(vertices)*info.VertexSize/sizeof(float));
    if(vertexData) *vertexData = buffer.VertexData.data();
  }
  if(update&sGEO_INDEX)
  {
    info.Index.Count = indices;
    buffer.IndexData.resize(indices);
    if(indexData) *indexData = buffer.IndexData.data();
  }
}

void sSystem_::GeoEnd(sInt handle,sInt vertices,sInt indices)
{
  auto &info = GeoHandle[handle];
  auto &buffer = GeometryBuffers.at(handle);
  if(vertices>=0) info.Vertex.Count = vertices;
  if(indices>=0) info.Index.Count = indices;
  if(info.Locked&sGEO_VERTEX)
  {
    if(!buffer.Vertices) glGenBuffers(1,&buffer.Vertices);
    glBindBuffer(GL_ARRAY_BUFFER,buffer.Vertices);
    glBufferData(GL_ARRAY_BUFFER,std::size_t(info.Vertex.Count)*info.VertexSize,buffer.VertexData.data(),
      info.Mode&sGEO_STATVB ? GL_STATIC_DRAW : GL_STREAM_DRAW);
  }
  if((info.Locked&sGEO_INDEX) && info.Index.Count)
  {
    if(!buffer.Indices) glGenBuffers(1,&buffer.Indices);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffer.Indices);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,std::size_t(info.Index.Count)*(info.Mode&sGEO_IND32B ? 4 : 2),
      buffer.IndexData.data(),info.Mode&sGEO_STATIB ? GL_STATIC_DRAW : GL_STREAM_DRAW);
  }
  buffer.Dirty &= ~info.Locked;
  info.Locked = 0;
}

sInt sSystem_::GeoDraw(sInt &handle)
{
  const auto &info = GeoHandle[handle];
  const auto &buffer = GeometryBuffers.at(handle);
  if(buffer.Dirty)
    return buffer.Dirty;
  if(!info.Vertex.Count)
    return 0;

  constexpr GLenum primitives[] = {0,GL_POINTS,GL_LINES,GL_TRIANGLES,GL_LINE_STRIP,GL_TRIANGLE_STRIP,GL_QUADS};
  const GLenum primitive = primitives[info.Mode&7];
  glBindBuffer(GL_ARRAY_BUFFER,buffer.Vertices);
  const auto stride = info.VertexSize;
  switch(info.FVF)
  {
    case sFVF_STANDARD: SetAttributes(Standard,stride); break;
    case sFVF_DOUBLE: SetAttributes(Double,stride); break;
    case sFVF_TSPACE: SetAttributes(TSpace,stride); break;
    case sFVF_COMPACT: SetAttributes(Compact,stride); break;
    case sFVF_XYZW: SetAttributes(XYZW,stride); break;
    case sFVF_TSPACE3: SetAttributes(TSpace3,stride); break;
    case sFVF_TSPACE3BIG: SetAttributes(TSpace3Big,stride); break;
  }
  ApplyRenderStates();
  BindTextures(BoundSetup>=0 && !Materials[BoundSetup].Pixel);
  MOJOSHADER_glProgramReady();
  MOJOSHADER_glProgramViewportInfo(ViewportX,ViewportY,Screen[0].XSize,Screen[0].YSize,RenderTargetBound);
  if(info.Index.Count)
  {
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffer.Indices);
    glDrawElements(primitive,info.Index.Count,info.Mode&sGEO_IND32B ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,nullptr);
  }
  else
    glDrawArrays(primitive,0,info.Vertex.Count);
  return 0;
}

void sSystem_::SetState(sU32 token,sU32 value)
{
  if(token<std::size(CurrentStates))
    CurrentStates[token] = value;
}

void sSystem_::SetStates(sU32 *stream)
{
  for(;*stream!=~0u;stream+=2) SetState(stream[0],stream[1]);
}

sInt sSystem_::MtrlAddSetup(const sU32 *states,const sU32 *vertex,const sU32 *pixel,const sInt *textures,sInt textureCount)
{
  const auto free = std::find_if(Materials.begin(),Materials.end(),[](auto &m){ return !m.References; });
  if(free==Materials.end())
    sFatal("Out of material handles");
  const auto *end = states;
  while(*end!=~0u) end+=2;
  free->States.assign(states,end+2);
  free->Vertex = Compile(vertex);

  // Pixel Shader 1.x bytecode leaves the texture dimensionality implicit.
  // The game binds these two lookup textures through reserved texture IDs.
  std::array<MOJOSHADER_samplerMap,MAX_TEXSTAGE> samplers;
  int samplerCount = 0;
  for(int stage=0;stage<textureCount;stage++)
  {
    if(textures[stage]==-2)
      samplers[samplerCount++] = {stage,MOJOSHADER_SAMPLER_CUBE};
    else if(textures[stage]==-3)
      samplers[samplerCount++] = {stage,MOJOSHADER_SAMPLER_VOLUME};
  }
  free->Pixel = Compile(pixel,samplers.data(),samplerCount);
  free->References = 1;
  return free-Materials.begin();
}

void sSystem_::MtrlAddRefSetup(sInt id) { ++Materials.at(id).References; }
void sSystem_::MtrlRemSetup(sInt id)
{
  auto &setup = Materials.at(id);
  if(--setup.References==0)
  {
    if(BoundSetup==id)
      MtrlClearCaches();
    DeleteSetup(setup);
  }
}

void sSystem_::MtrlClearCaches()
{
  BoundSetup = -1;
  MOJOSHADER_glBindShaders(nullptr,nullptr);
}

void sSystem_::MtrlSetSetup(sInt id)
{
  auto &setup = Materials.at(id);
  SetStates(setup.States.data());
  if(BoundSetup!=id)
  {
    MOJOSHADER_glBindShaders(setup.Vertex,setup.Pixel);
    MOJOSHADER_glShader *vertex,*pixel;
    MOJOSHADER_glGetBoundShaders(&vertex,&pixel);
    if(vertex!=setup.Vertex || pixel!=setup.Pixel)
      sFatal("Could not link game shaders: %s",MOJOSHADER_glGetError());
    BoundSetup = id;
  }
}

void sSystem_::MtrlSetInstance(const sMaterialInstance &instance)
{
  TextureCount = instance.NumTextures;
  std::copy_n(instance.Textures,TextureCount,CurrentTextures);
  if(instance.NumVSConstants)
    MOJOSHADER_glSetVertexShaderUniformF(0,&instance.VSConstants[0].x,instance.NumVSConstants);
  if(instance.NumPSConstants)
    MOJOSHADER_glSetPixelShaderUniformF(0,&instance.PSConstants[0].x,instance.NumPSConstants);
}
