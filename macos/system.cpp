#include "platform.hpp"
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include "kkriegergame.hpp"
#include "genmesh.hpp"

#include <CoreGraphics/CoreGraphics.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

sSystem_ *sSystem;
sBroker_ *sBroker;
sInt IntroTargetAspect;
sInt IntroLoop;
sBool IntroHighTexRes = sTRUE;
sBool IntroStereo3D = sTRUE;
extern KKriegerGame *Game;

namespace macos
{
  SDL_Window *Window;
}

namespace
{
  sSystem_ System{};
  std::string DocumentPath;
  bool Running = true;
  int TestClock = -1;
  bool Loading;
  int MouseX,MouseY;
  bool MouseCaptured;
  SDL_AudioDeviceID Audio;
  sSoundHandler SoundHandler;
  void *SoundUser;
  unsigned PlayedFrames;
  CTFontRef Font;
  CGContextRef FontContext;
  std::vector<std::uint8_t> FontGray;
  std::vector<sU32> FontPixels;

  struct Voice
  {
    unsigned Frame = 0;
    float Volume = 0, Pan = 0;
    float Attenuation = 1;
    bool Playing = false;
  };

  struct Sample
  {
    std::vector<sS16> Stereo;
    std::array<Voice,sMAXSAMPLEBUFFER> Voices;
    int Count = 0, Next = 0;
    bool Spatial = false;
  };

  std::array<Sample,sMAXSAMPLEHANDLE> Samples;
  sVector ListenerPosition,ListenerRight;
  float ListenerRolloff = 1.0f;

  struct AudioLock
  {
    AudioLock() { if(Audio) SDL_LockAudioDevice(Audio); }
    ~AudioLock() { if(Audio) SDL_UnlockAudioDevice(Audio); }
  };

  using SamplePeaks = std::array<int,sMAXSAMPLEHANDLE>;

  void MixAudio(void *userdata,Uint8 *stream,int size)
  {
    // Only the offline replay requests per-effect levels. Music can otherwise
    // make a completely silent effects bank pass the audio check.
    auto *peaks = static_cast<SamplePeaks *>(userdata);
    auto *output = reinterpret_cast<sS16 *>(stream);
    const int frames = size/(2*sizeof(sS16));
    if(SoundHandler)
    {
      SoundHandler(output,frames,SoundUser);
      PlayedFrames += frames;
    }
    else
      std::memset(output,0,size);

    std::array<int,2048> mixed;
    for(int start=0;start<frames;start+=mixed.size()/2)
    {
      const auto count = std::min(frames-start,static_cast<int>(mixed.size()/2));
      std::copy_n(output+2*start,2*count,mixed.data());
      for(std::size_t handle=0;handle<Samples.size();handle++)
      {
        auto &sample = Samples[handle];
        for(auto &voice : sample.Voices)
        {
          if(!voice.Playing)
            continue;
          const float volume = voice.Volume*voice.Attenuation;
          const float left = volume*std::min(1.0f,1.0f-voice.Pan);
          const float right = volume*std::min(1.0f,1.0f+voice.Pan);
          for(int i=0;i<count && voice.Playing;i++)
          {
            const float l = sample.Stereo[2*voice.Frame]*left;
            const float r = sample.Stereo[2*voice.Frame+1]*right;
            mixed[2*i] += l;
            mixed[2*i+1] += r;
            if(peaks)
              (*peaks)[handle] = std::max((*peaks)[handle],int(std::max(std::abs(l),std::abs(r))));
            voice.Playing = 2*++voice.Frame<sample.Stereo.size();
          }
        }
      }
      for(int i=0;i<2*count;i++)
        output[2*start+i] = std::clamp(mixed[i],-32768,32767);
    }
  }

  sU32 TranslateKey(SDL_Keycode key)
  {
    switch(key)
    {
      case SDLK_RETURN: case SDLK_KP_ENTER: return sKEY_ENTER;
      case SDLK_ESCAPE: return sKEY_ESCAPE;
      case SDLK_UP: return sKEY_UP;
      case SDLK_DOWN: return sKEY_DOWN;
      case SDLK_LEFT: return sKEY_LEFT;
      case SDLK_RIGHT: return sKEY_RIGHT;
      case SDLK_LSHIFT: return sKEY_SHIFTL;
      case SDLK_RSHIFT: return sKEY_SHIFTR;
      case SDLK_LCTRL: return sKEY_CTRLL;
      case SDLK_RCTRL: return sKEY_CTRLR;
      case SDLK_LALT: return sKEY_ALT;
      case SDLK_RALT: return sKEY_ALTGR;
      default: return key>0 && key<128 ? key : 0;
    }
  }

  std::vector<UniChar> FontText(const sChar *text,sInt count)
  {
    std::vector<UniChar> wide;
    wide.reserve(count);
    for(int i=0;i<count;i++)
      wide.push_back(static_cast<unsigned char>(text[i]));
    return wide;
  }

  std::string DefaultDocument()
  {
    char *base = SDL_GetBasePath();
    if(!base)
      return {};
    auto path = std::filesystem::path(base)/GAME_DATA_NAME;
    SDL_free(base);
    return path.string();
  }

  void QueueKey(SDL_Keycode key,Uint32 type)
  {
    SDL_Event event{};
    event.type = type;
    event.key.keysym.sym = key;
    SDL_PushEvent(&event);
  }

  std::vector<sU32> ReadScreen(int x,int y,int width,int height)
  {
    std::vector<sU32> pixels(width*height);
    GLint framebuffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING_EXT,&framebuffer);
    glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT,0);
    glReadPixels(x,y,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT,framebuffer);
    return pixels;
  }

  bool HasVisualDetail(int x,int y,int width,int height)
  {
    const auto pixels = ReadScreen(x,y,width,height);
    const auto first = pixels.front()&0xffffff;
    return std::count_if(pixels.begin(),pixels.end(),[first](auto pixel){ return (pixel&0xffffff)!=first; })>width;
  }

  bool HasRenderedMenu()
  {
    if(Game->Switches[KGS_GAME]!=KGS_GAME_START)
      return false;
    // Sample each line of the exported menu. A single uniform background or
    // a collapsed scene transform can still have nonuniform pixels elsewhere.
    const int height = System.ConfigY;
#if KKRIEGER_2004
    for(int row : {43,54,65})
#else
    for(int row : {32,43,54,65})
#endif
      if(!HasVisualDetail(System.ConfigX/4,height*row/100,System.ConfigX/2,height/25))
        return false;
    return HasVisualDetail(System.ConfigX/4,height*65/100,System.ConfigX/4,height/25);
  }

  bool SceneHasDetail()
  {
    return HasVisualDetail(System.ConfigX/4,System.ConfigY/3,System.ConfigX/2,System.ConfigY/3);
  }

  void CheckCubeGeometry()
  {
    sFSRT identity{};
    identity.s.x = identity.s.y = identity.s.z = 1;
    constexpr int cases[][4] = {{1,1,1,6},{1,2,1,10},{1,1,8,34},{2,3,4,52}};
    for(const auto &test : cases)
    {
      auto *mesh = Mesh_Cube(test[0],test[1],test[2],0,identity);
      auto low = mesh->VertPos(0), high = low;
      for(int i=1;i<mesh->VertCount;i++)
        for(int axis=0;axis<3;axis++)
        {
          low[axis] = std::min(low[axis],mesh->VertPos(i)[axis]);
          high[axis] = std::max(high[axis],mesh->VertPos(i)[axis]);
        }
      bool valid = mesh->Face.Count==test[3];
      for(int axis=0;axis<3;axis++)
        valid &= std::abs(high[axis]-low[axis]-1)<0.001f;
      mesh->Release();
      if(!valid)
        sFatal("Incorrect cube geometry for %d x %d x %d subdivisions",test[0],test[1],test[2]);
    }
  }

#if KKRIEGER_2004
  bool HasProjectileGlow()
  {
    // On the first shot the core crosses the left patch and the sparks
    // trail through the right. Solid white quads clip over 2,000 pixels there.
    const int w = System.ConfigX/8, h = System.ConfigY/4;
    auto highlights = [=](int x) {
      const auto pixels = ReadScreen(x,System.ConfigY/3,w,h);
      return std::count_if(pixels.begin(),pixels.end(),[](sU32 p){ return (p&0xf8f8f8)==0xf8f8f8; });
    };
    return highlights(4*w)>w*h/100 && highlights(5*w)<w*h/25;
  }

  struct ReleaseReplay
  {
    int monsters = 0, ammoBeforeBurst = 0;
    int shotPeak = 0, impactPeak = 0, explosionPeak = 0, damagePeak = 0, burstPeak = 0;
    bool projectileGlow = false;
    bool started = false, fired = false, pickup = false, damaged = false;
    bool killed = false, attacked = false, restarted = false;
    bool doorOpened = false, crossedDoor = false, automatic = false;

    void Input(int frame)
    {
      // Sample the title card. Use five ticks per frame for the walk through
      // the door and two ticks per frame for the rest of the replay.
      if(frame==0)
        TestClock += 15000;
      if(frame>=455 && frame<660)
        TestClock += 30;
      if(frame==398 || frame==452)
      {
        // Aim at the first attacker, then turn back towards the door.
        const int direction = frame==398 ? 1 : -1;
        MouseX -= 21*direction;
        MouseY += 30*direction;
      }
      for(int click : {153,405,420,605})
      {
        const int hold = click==605 ? 23 : 2;
        if(frame==click || frame==click+hold)
        {
          SDL_Event event{};
          event.type = frame==click ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
          event.button.button = SDL_BUTTON_LEFT;
          SDL_PushEvent(&event);
        }
      }
    }

    void Observe(int frame,const SamplePeaks &peaks)
    {
      const auto &player = Game->Player;
      if(frame>=153 && frame<185) shotPeak = std::max(shotPeak,peaks[19]);
      if(frame>=200 && frame<240) impactPeak = std::max(impactPeak,peaks[20]);
      if(frame>=420 && frame<475) explosionPeak = std::max(explosionPeak,peaks[14]);
      if(frame>=455 && frame<600) damagePeak = std::max(damagePeak,peaks[10]);
      if(frame>=605 && frame<640) burstPeak = std::max(burstPeak,peaks[19]);
      if(frame==149)
      {
        monsters = Game->Monsters.Count;
        float nearest = 1000;
        for(int i=0;i<monsters;i++)
        {
          auto &m = *Game->Monsters[i];
          if(m.State>=KMS_INRANGE)
            nearest = std::min(nearest,std::hypot(m.Collider.Pos.x-Game->PlayerPos.x,m.Collider.Pos.z-Game->PlayerPos.z));
        }
        started = Game->PlayerCell && player.Life==100 && player.LifeMax==100 &&
          player.Ammo[0]==100 && player.CurrentWeapon==0 && nearest>30 && nearest<37 &&
          std::abs(Game->PlayerPos.z+21)<0.01f && std::abs(Game->PlayerPos.x)<0.01f;
        std::fprintf(stderr,"Opening group at %.2f units, %d live monsters.\n",nearest,monsters);
      }
      if(frame==156 && Game->Shots.Count==1)
      {
        auto &shot = Game->Shots[0];
        fired = shot.Mode==1 && player.Ammo[0]==99 && shot.Matrix.l.z-shot.OldPos.z>0.24f;
      }
      if(frame==159)
        projectileGlow = HasProjectileGlow();
      if(frame==390)
        pickup = player.Ammo[0]==199 && Game->Shots.Count==0;
      if(frame>=420 && frame<445)
        for(int i=0;i<Game->Monsters.Count;i++)
        {
          auto &m = *Game->Monsters[i];
          damaged |= m.State==KMS_ACTIVE && m.LifeMax==20 && m.Life==10;
        }
      if(frame==450)
        killed = Game->Monsters.Count==monsters-1 && player.Ammo[0]==197;
      if(frame>=515 && frame<=560)
        doorOpened |= Game->Switches[221]!=0;
      if(frame==600)
      {
        attacked = player.Life<100 && player.Life>0;
        crossedDoor = doorOpened && !Game->Switches[221] && Game->PlayerCell &&
          Game->PlayerPos.z>30 && player.Weapon[1] && player.CurrentWeapon==1;
        ammoBeforeBurst = player.Ammo[0];
      }
      if(frame==640)
        automatic = player.CurrentWeapon==1 && ammoBeforeBurst-player.Ammo[0]>=6;
      if(frame==737)
        restarted = Game->PlayerCell && std::abs(Game->PlayerPos.z+21)<0.01f &&
          player.Life==100 && player.Ammo[0]==100 && Game->Monsters.Count==monsters &&
          !player.Weapon[1] && Game->Shots.Count==0 && Game->RestartCount>=3;
    }

    bool Passed() const
    {
      std::fprintf(stderr,"Spawn %d, shot %d, pickups %d, enemy hit %d, kill %d, player hit %d, "
        "first door and weapon %d, automatic fire %d, restart %d.\n",
        started,fired,pickup,damaged,killed,attacked,crossedDoor,automatic,restarted);
      const auto audible = std::count_if(Samples.begin(),Samples.end(),[](const Sample &sample) {
        return std::any_of(sample.Stereo.begin(),sample.Stereo.end(),[](int value){ return std::abs(value)>256; });
      });
      std::fprintf(stderr,"Projectile glow %d, %td audible effects. Peaks for shot %d, wall %d, explosion %d, damage %d, burst %d.\n",
        projectileGlow,audible,shotPeak,impactPeak,explosionPeak,damagePeak,burstPeak);
      return started && fired && pickup && damaged && killed && attacked && crossedDoor && automatic && restarted &&
        projectileGlow && audible==25 && shotPeak>4000 && impactPeak>2000 && explosionPeak>4000 && damagePeak>4000 && burstPeak>4000;
    }
  };
#endif

  bool HasCorridorLighting()
  {
    // The opening corridor used to have large clipped highlights on the floor.
    const auto floor = ReadScreen(System.ConfigX/4,System.ConfigY/6,System.ConfigX/2,System.ConfigY/6);
    const auto clipped = std::count_if(floor.begin(),floor.end(),[](sU32 pixel){ return (pixel&0xf8f8f8)==0xf8f8f8; });
    return std::size_t(clipped)<floor.size()/20;
  }
}

bool macos::PumpEvents(bool forwardInput)
{
  SDL_Event event;
  while(SDL_PollEvent(&event))
  {
    switch(event.type)
    {
      case SDL_QUIT:
        Running = false;
        break;
      case SDL_WINDOWEVENT:
        if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST)
        {
          SDL_SetRelativeMouseMode(SDL_FALSE);
          if(forwardInput)
            for(const sU32 key : {'w','a','s','d'})
              sAppHandler(sAPPCODE_KEY,key|sKEYQ_BREAK);
          if(forwardInput)
            sAppHandler(sAPPCODE_KEY,sKEY_MOUSEL|sKEYQ_BREAK);
        }
        if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED && MouseCaptured)
          SDL_SetRelativeMouseMode(SDL_TRUE);
        break;
      case SDL_KEYDOWN:
      case SDL_KEYUP:
        if(forwardInput)
        {
          const sU32 code = TranslateKey(event.key.keysym.sym);
          if(code)
          {
            const sU32 modifier = code==sKEY_ESCAPE && (event.key.keysym.mod&KMOD_SHIFT) ? sKEYQ_SHIFT : 0;
            sAppHandler(sAPPCODE_KEY,code | modifier | (event.type==SDL_KEYUP ? sKEYQ_BREAK : 0));
          }
        }
        break;
      case SDL_MOUSEMOTION:
        if(forwardInput && SDL_GetRelativeMouseMode())
        {
          MouseX += event.motion.xrel;
          MouseY += event.motion.yrel;
        }
        break;
      case SDL_MOUSEBUTTONDOWN:
      case SDL_MOUSEBUTTONUP:
        if(forwardInput)
        {
          const sU32 code = event.button.button==SDL_BUTTON_LEFT ? sKEY_MOUSEL
                           : event.button.button==SDL_BUTTON_RIGHT ? sKEY_MOUSER
                           : event.button.button==SDL_BUTTON_MIDDLE ? sKEY_MOUSEM : 0;
          if(code)
            sAppHandler(sAPPCODE_KEY,code | (event.type==SDL_MOUSEBUTTONUP ? sKEYQ_BREAK : 0));
        }
        break;
    }
  }
  return Running;
}

int main(int argc,char **argv)
{
  SDL_SetMainReady();
  sSystem = &System;
  if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_TIMER)<0)
    sFatal("SDL initialization failed: %s",SDL_GetError());

  const bool smokeTest = argc==2 && std::strcmp(argv[1],"--smoke-test")==0;
  if(argc!=1 && !smokeTest)
    sFatal("Usage: Kkrieger [--smoke-test]");
  DocumentPath = DefaultDocument();

  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,1);
  // The original renderer accumulates specular lighting in destination alpha.
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,8);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE,8);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
  System.ConfigX = 1024;
  System.ConfigY = 768;
  macos::Window = SDL_CreateWindow(".kkrieger",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
    System.ConfigX,System.ConfigY,SDL_WINDOW_OPENGL);
  if(!macos::Window)
    sFatal("Could not open the game window: %s",SDL_GetError());
  const auto gl = SDL_GL_CreateContext(macos::Window);
  if(!gl)
    sFatal("Could not create an OpenGL context: %s",SDL_GetError());
  GLint alphaBits = 0;
  glGetIntegerv(GL_ALPHA_BITS,&alphaBits);
  if(alphaBits<8)
    sFatal("The game requires an eight-bit OpenGL alpha buffer");
  SDL_GL_SetSwapInterval(1);

  System.Screen[0].XSize = System.ConfigX;
  System.Screen[0].YSize = System.ConfigY;
  System.ViewportX = System.ConfigX;
  System.ViewportY = System.ConfigY;
  System.LastMatrix.Init();
  System.LastCamera.Init();
  System.LastViewProject.Init();
  System.LastProjection.Init();
  System.GpuMask = 0;
  macos::InitRenderer();

  SDL_AudioSpec format{};
  format.freq = 44100;
  format.format = AUDIO_S16SYS;
  format.channels = 2;
  format.samples = 1024;
  format.callback = MixAudio;
  if(!smokeTest)
  {
    Audio = SDL_OpenAudioDevice(nullptr,0,&format,nullptr,0);
    if(!Audio)
      sDPrintF("Could not open audio: %s\n",SDL_GetError());
  }

  sInitTypes();
  sAppHandler(sAPPCODE_CONFIG,0);
  if(smokeTest) TestClock = 0;
  sAppHandler(sAPPCODE_INIT,0);
  if(smokeTest) CheckCubeGeometry();
  if(Audio) SDL_PauseAudioDevice(Audio,0);

#if KKRIEGER_2004
  constexpr int frameLimit = 745;
  ReleaseReplay replay;
#else
  constexpr int frameLimit = 320;
#endif
  constexpr int movementStart = 150;
  struct KeyStroke { int Frame; SDL_Keycode Key; int Hold = 2; };
  constexpr KeyStroke controls[] = {
#if KKRIEGER_2004
    {12,SDLK_SPACE}, {48,SDLK_DOWN}, {56,SDLK_RETURN}, {80,SDLK_ESCAPE},
    {96,SDLK_UP}, {104,SDLK_RETURN}, {movementStart,SDLK_w,238},
    {283,SDLK_ESCAPE}, {298,SDLK_RETURN}, {455,SDLK_w,142},
    {555,SDLK_d,5}, {663,SDLK_ESCAPE}, {672,SDLK_DOWN}, {682,SDLK_RETURN},
#else
    {12,SDLK_SPACE}, {48,SDLK_DOWN}, {52,SDLK_DOWN}, {56,SDLK_RETURN},
    {64,SDLK_RIGHT}, {88,SDLK_ESCAPE},
    {96,SDLK_UP}, {100,SDLK_UP}, {104,SDLK_RETURN},
    {movementStart,SDLK_w,125}, {283,SDLK_ESCAPE}, {298,SDLK_RETURN},
#endif
  };
  int frames = 0;
  bool renderedIntro = false;
  bool renderedMenu = false;
  bool menuNavigation = false;
  bool moved = false;
  bool renderedLighting = false;
  bool renderedPause = false;
  bool renderedLevel = false;
  bool renderedAudio = false;
  sVector startPosition{};
  while(macos::PumpEvents(true))
  {
    if(smokeTest)
    {
      TestClock += 20;
#if KKRIEGER_2004
      replay.Input(frames);
#endif
      if(frames==movementStart)
        startPosition = Game->PlayerPos;
      for(const auto &stroke : controls)
      {
        if(frames==stroke.Frame) QueueKey(stroke.Key,SDL_KEYDOWN);
        if(frames==stroke.Frame+stroke.Hold) QueueKey(stroke.Key,SDL_KEYUP);
      }
    }
    sAppHandler(sAPPCODE_PAINT,0);
    const bool captureMouse = !smokeTest && Game->Switches[KGS_GAME]==KGS_GAME_RUN;
    if(captureMouse!=MouseCaptured)
    {
      MouseCaptured = captureMouse;
      const bool focused = SDL_GetWindowFlags(macos::Window)&SDL_WINDOW_INPUT_FOCUS;
      SDL_SetRelativeMouseMode(captureMouse && focused ? SDL_TRUE : SDL_FALSE);
    }
    if(Loading)
    {
      SDL_SetWindowTitle(macos::Window,".kkrieger");
      Loading = false;
    }
    if(smokeTest)
    {
      std::array<sS16,2048> audio{};
      SamplePeaks peaks{};
      MixAudio(&peaks,reinterpret_cast<Uint8 *>(audio.data()),sizeof(audio));
      renderedAudio |= std::any_of(audio.begin(),audio.end(),[](auto sample){ return sample!=0; });
#if KKRIEGER_2004
      replay.Observe(frames,peaks);
#endif
      if(frames==11) renderedIntro = Game->GetNewRoot()==0 && SceneHasDetail();
      if(frames==47) renderedMenu = HasRenderedMenu();
#if KKRIEGER_2004
      if(frames==71)
        menuNavigation = Game->Switches[KGS_GAME]==KGS_GAME_CREDITS && SceneHasDetail();
      if(frames==94)
        menuNavigation &= HasRenderedMenu();
#else
      if(frames==71)
        menuNavigation = Game->Switches[KGS_GAME]==KGS_GAME_OPTIONS && Game->Switches[KGS_RESOLUTION]==2 && SceneHasDetail();
      if(frames==94)
      {
        int width,height;
        SDL_GL_GetDrawableSize(macos::Window,&width,&height);
        menuNavigation &= width==1024 && height==768 && System.ConfigX==width && HasRenderedMenu();
      }
#endif
      if(frames==275)
        moved = Game->PlayerCell && Game->PlayerPos.z-startPosition.z>5.0f;
      if(frames==movementStart-1)
        renderedLighting = Game->Switches[KGS_GAME]==KGS_GAME_RUN && SceneHasDetail() && HasCorridorLighting();
      if(frames==290)
        renderedPause = Game->Switches[KGS_GAME]==KGS_GAME_INGAME && SceneHasDetail();
      if(frames==frameLimit-1)
        renderedLevel = Game->Switches[KGS_GAME]==KGS_GAME_RUN && SceneHasDetail();
      const auto error = glGetError();
      if(error!=GL_NO_ERROR)
        sFatal("OpenGL error %x on frame %d",error,frames);
    }
    SDL_GL_SwapWindow(macos::Window);
    if(smokeTest && ++frames==frameLimit)
      break;
  }

  if(Audio)
  {
    SDL_CloseAudioDevice(Audio);
    Audio = 0;
  }
  sAppHandler(sAPPCODE_EXIT,0);
  macos::ExitRenderer();
  SDL_GL_DeleteContext(gl);
  SDL_DestroyWindow(macos::Window);
  SDL_Quit();
  if(smokeTest)
  {
    std::fprintf(stderr,"Presented %d frames. Intro: %s. Menu: %s. Menu navigation: %s. Lighting: %s. Pause: %s. Level: %s. Audio: %s. Movement: %s.\n",
      frames,renderedIntro?"pass":"fail",renderedMenu?"pass":"fail",menuNavigation?"pass":"fail",renderedLighting?"pass":"fail",renderedPause?"pass":"fail",
      renderedLevel?"pass":"fail",renderedAudio?"pass":"fail",moved?"pass":"fail");
    bool passed = renderedIntro && renderedMenu && menuNavigation && renderedLighting && renderedPause && renderedLevel && renderedAudio && moved;
#if KKRIEGER_2004
    passed &= replay.Passed();
#endif
    return frames==frameLimit && passed ? 0 : 1;
  }
  return 0;
}

void sSystem_::Log(sChar *msg) { std::fputs(msg,stderr); }
void sSystem_::Abort(sChar *msg)
{
  std::fprintf(stderr,".kkrieger: %s\n",msg);
  std::exit(1);
}
void sSystem_::Exit() { Running = false; }
void sSystem_::Tag() {}
sChar *sSystem_::GetCmdLine() { return DocumentPath.data(); }
sInt sSystem_::GetTime() { return TestClock>=0 ? TestClock : static_cast<sInt>(SDL_GetTicks()); }

void sSystem_::GetInput(sInt id,sInputData &data)
{
  data = {};
  if(id==0)
  {
    data.Type = sIDT_MOUSE;
    data.AnalogCount = 2;
    data.Analog[0] = MouseX;
    data.Analog[1] = MouseY;
    data.Digital = SDL_GetMouseState(nullptr,nullptr);
  }
}

void sSystem_::SetWinMouse(sInt x,sInt y) { SDL_WarpMouseInWindow(macos::Window,x,y); }

void sSystem_::Progress(sInt done,sInt max)
{
  static Uint32 lastUpdate = 0;
  const Uint32 now = SDL_GetTicks();
  if(now-lastUpdate<40 || max<=0)
    return;
  if(!macos::PumpEvents(false))
    std::exit(0);
  lastUpdate = now;
  Loading = true;
  const std::string title = ".kkrieger — loading " + std::to_string(std::clamp(done,0,max)*100LL/max) + "%";
  SDL_SetWindowTitle(macos::Window,title.c_str());
  sViewport viewport;
  viewport.Init();
  SetViewport(viewport);
  Clear(sVCF_ALL,0xff121212);
  glEnable(GL_SCISSOR_TEST);
  glScissor(ConfigX/8,ConfigY/2,((ConfigX*3/4)*std::clamp(done,0,max))/max,6);
  glClearColor(0.75f,0.75f,0.75f,1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_SCISSOR_TEST);
  SDL_GL_SwapWindow(macos::Window);
}

void sSystem_::WaitForKey() { SDL_SetWindowTitle(macos::Window,".kkrieger"); }

sU8 *sSystem_::LoadFile(const sChar *name,sInt &size)
{
  size = 0;
  std::ifstream input(name,std::ios::binary|std::ios::ate);
  const auto end = input.tellg();
  if(end<=0 || end>std::numeric_limits<sInt>::max())
    return nullptr;
  input.seekg(0);
  auto *data = new sU8[static_cast<std::size_t>(end)];
  if(!input.read(reinterpret_cast<char *>(data),std::streamsize(end)))
  {
    delete[] data;
    return nullptr;
  }
  size = static_cast<sInt>(end);
  if(DocumentPath==name)
  {
    // Both historical graphs use implicit section boundaries. Only pass the
    // exact document checked at configure time to the player.
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data,size,digest);
    char hex[2*CC_SHA256_DIGEST_LENGTH+1];
    for(unsigned i=0;i<sizeof(digest);i++)
      std::snprintf(hex+2*i,3,"%02x",digest[i]);
    if(std::strcmp(hex,GAME_DATA_SHA256)!=0)
      sFatal("Game document is incomplete or has changed: %s",name);
  }
  return data;
}

sU8 *sSystem_::LoadFile(const sChar *name)
{
  sInt size;
  return LoadFile(name,size);
}

sBool sSystem_::SaveFile(const sChar *name,const sU8 *data,sInt size)
{
  std::ofstream output(name,std::ios::binary);
  return static_cast<bool>(output.write(reinterpret_cast<const char *>(data),size));
}

sBool sSystem_::LoadBitmapCore(const sU8 *data,sInt size,sInt &width,sInt &height,sU8 *&out)
{
  const auto bytes = CFDataCreateWithBytesNoCopy(nullptr,data,size,kCFAllocatorNull);
  const auto source = CGImageSourceCreateWithData(bytes,nullptr);
  CFRelease(bytes);
  if(!source)
    return sFALSE;
  const auto image = CGImageSourceCreateImageAtIndex(source,0,nullptr);
  CFRelease(source);
  if(!image)
    return sFALSE;
  width = CGImageGetWidth(image);
  height = CGImageGetHeight(image);
  out = new sU8[std::size_t(width)*height*4];
  const auto space = CGColorSpaceCreateDeviceRGB();
  const auto context = CGBitmapContextCreate(out,width,height,8,width*4,space,
    kCGBitmapByteOrder32Little|kCGImageAlphaPremultipliedFirst);
  CGColorSpaceRelease(space);
  if(context)
  {
    CGContextDrawImage(context,CGRectMake(0,0,width,height),image);
    CGContextRelease(context);
  }
  CGImageRelease(image);
  if(!context)
  {
    delete[] out;
    out = nullptr;
  }
  return context!=nullptr;
}

sInt sSystem_::FontBegin(sInt width,sInt height,const sChar *name,sInt glyphWidth,sInt glyphHeight,sInt style)
{
  const auto fontName = CFStringCreateWithCString(nullptr,*name ? name : "Arial",kCFStringEncodingWindowsLatin1);
  Font = CTFontCreateWithName(fontName ? fontName : CFSTR("Arial"),std::max(1,glyphHeight),nullptr);
  if(fontName) CFRelease(fontName);
  if(glyphWidth>0)
  {
    const UniChar character = 'n';
    CGGlyph glyph;
    CTFontGetGlyphsForCharacters(Font,&character,&glyph,1);
    const double advance = CTFontGetAdvancesForGlyphs(Font,kCTFontOrientationHorizontal,&glyph,nullptr,1);
    if(advance>0)
    {
      auto scale = CGAffineTransformMakeScale(glyphWidth/advance,1);
      const auto scaled = CTFontCreateCopyWithAttributes(Font,0,&scale,nullptr);
      CFRelease(Font);
      Font = scaled;
    }
  }
  FontGray.assign(std::size_t(width)*height,0);
  FontPixels.assign(FontGray.size(),0);
  FontMem = FontPixels.data();
  const auto space = CGColorSpaceCreateDeviceGray();
  FontContext = CGBitmapContextCreate(FontGray.data(),width,height,8,width,space,kCGImageAlphaNone);
  CGColorSpaceRelease(space);
  if(!FontContext)
    sFatal("Could not allocate font bitmap");
  CGContextSetGrayFillColor(FontContext,1,1);
  CGContextSetShouldAntialias(FontContext,(style&4)!=0);
  return std::ceil(CTFontGetAscent(Font)+CTFontGetDescent(Font)+CTFontGetLeading(Font));
}

sInt sSystem_::FontWidth(const sChar *text,sInt count)
{
  const auto chars = FontText(text,count);
  std::vector<CGGlyph> glyphs(count);
  CTFontGetGlyphsForCharacters(Font,chars.data(),glyphs.data(),count);
  return std::lround(CTFontGetAdvancesForGlyphs(Font,kCTFontOrientationHorizontal,glyphs.data(),nullptr,count));
}

void sSystem_::FontCharWidth(sInt ch,sInt *widths)
{
  const UniChar character = ch;
  CGGlyph glyph;
  CTFontGetGlyphsForCharacters(Font,&character,&glyph,1);
  const CGRect bounds = CTFontGetBoundingRectsForGlyphs(Font,kCTFontOrientationHorizontal,&glyph,nullptr,1);
  const auto advance = std::lround(CTFontGetAdvancesForGlyphs(Font,kCTFontOrientationHorizontal,&glyph,nullptr,1));
  widths[0] = std::floor(CGRectGetMinX(bounds));
  widths[1] = std::ceil(CGRectGetMaxX(bounds))-widths[0];
  widths[2] = advance-widths[0]-widths[1];
}

void sSystem_::FontPrint(sInt x,sInt y,const sChar *text,sInt count)
{
  const auto chars = FontText(text,count);
  FontPrint(x,y,chars.data(),count);
}

void sSystem_::FontPrint(sInt x,sInt y,const sU16 *text,sInt count)
{
  if(count<=0)
    return;
  std::vector<CGGlyph> glyphs(count);
  std::vector<CGSize> advance(count);
  std::vector<CGPoint> positions(count);
  CTFontGetGlyphsForCharacters(Font,text,glyphs.data(),count);
  CTFontGetAdvancesForGlyphs(Font,kCTFontOrientationHorizontal,glyphs.data(),advance.data(),count);
  CGFloat left = x;
  const CGFloat baseline = CGBitmapContextGetHeight(FontContext)-y-CTFontGetAscent(Font);
  for(int i=0;i<count;i++)
  {
    positions[i] = CGPointMake(left,baseline);
    left += advance[i].width;
  }
  CTFontDrawGlyphs(Font,glyphs.data(),positions.data(),count,FontContext);
}

sU32 *sSystem_::FontBitmap()
{
  for(std::size_t i=0;i<FontGray.size();i++)
    FontPixels[i] = FontGray[i]*0x010101u;
  return FontPixels.data();
}

void sSystem_::FontEnd()
{
  CGContextRelease(FontContext);
  CFRelease(Font);
  FontContext = nullptr;
  Font = nullptr;
  FontMem = nullptr;
}

void sSystem_::SetSoundHandler(sSoundHandler hnd,sInt,void *user)
{
  const AudioLock lock;
  SoundHandler = hnd;
  SoundUser = user;
  PlayedFrames = 0;
}
sInt sSystem_::GetCurrentSample()
{
  const AudioLock lock;
  return PlayedFrames;
}

sInt sSystem_::SampleAdd(sS16 *data,sInt size,sInt count,sInt handle,sBool spatial)
{
  const AudioLock lock;
  if(handle<0)
  {
    const auto free = std::find_if(Samples.begin(),Samples.end(),[](auto &s){ return s.Count==0; });
    handle = free-Samples.begin();
  }
  if(handle>=sMAXSAMPLEHANDLE || size<=0)
    return -1;
  auto &sample = Samples[handle];
  sample = {};
  sample.Stereo.assign(data,data+2*size);
  sample.Count = std::clamp(count,1,sMAXSAMPLEBUFFER);
  sample.Spatial = spatial;
  if(spatial)
  {
    for(int i=0;i<size;i++)
      sample.Stereo[2*i] = sample.Stereo[2*i+1] = (int(data[2*i])+data[2*i+1])/2;
  }
  return handle;
}

sInt sSystem_::SamplePlay(sInt handle,sF32 volume,sF32 pan,sInt)
{
  const AudioLock lock;
  if(handle<0 || handle>=sMAXSAMPLEHANDLE || Samples[handle].Count==0)
    return -1;
  auto &sample = Samples[handle];
  const int index = sample.Next;
  sample.Next = (index+1)%sample.Count;
  auto &voice = sample.Voices[index];
  voice = {};
  voice.Playing = true;
#if KKRIEGER_2004
  // The release uses 2000 * ln(volume) hundredths of a decibel and
  // specifies pan in dB of attenuation on the quieter stereo channel.
  voice.Volume = std::pow(std::clamp(volume,0.0f,1.0f),std::log(10.0f));
  voice.Pan = std::copysign(1.0f-std::pow(10.0f,-std::min(std::abs(pan),100.0f)/20.0f),pan);
#else
  voice.Volume = volume;
  voice.Pan = std::clamp(pan,-1.0f,1.0f);
#endif
  return index;
}

void sSystem_::Sample3DParam(sInt handle,sInt index,const sVector &pos,const sVector &,sF32 minDist,sF32 maxDist)
{
  const AudioLock lock;
  if(handle<0 || handle>=sMAXSAMPLEHANDLE || index<0 || index>=Samples[handle].Count)
    return;
  auto &sample = Samples[handle];
  if(!sample.Spatial)
    return;
  auto &voice = sample.Voices[index];
  sVector offset;
  offset.Sub3(pos,ListenerPosition);
  const float distance = offset.Abs3();
  voice.Attenuation = distance>maxDist ? 0.0f : minDist/(minDist+ListenerRolloff*std::max(0.0f,distance-minDist));
  voice.Pan = distance>0 ? std::clamp(offset.Dot3(ListenerRight)/distance,-1.0f,1.0f) : 0;
}

void sSystem_::Sample3DListener(const sVector &pos,const sVector &,const sVector &up,const sVector &fwd,sF32,sF32 rolloff)
{
  ListenerPosition = pos;
  ListenerRight.Cross3(up,fwd);
  ListenerRolloff = rolloff;
}

void sSystem_::Sample3DCommit() {}
