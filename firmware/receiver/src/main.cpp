#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_timer.h>
#include <driver/adc.h>
#include <stdarg.h>
#include <Arduino_GFX_Library.h>
#include "firmware_identity.h"
#include "wireless.h"
#include "eyes_core.h"

// Wi-Fi control receiver. Default LISTEN state: radio OFF, acoustic frames decoded with the
// saved frequency profile + timing; a valid frame flashes GPIO2 three times.
// LISTEN uses a rolling noise floor (timing_core.h) that arriving frames cannot spoil.
// Jar creature (PZ027 and later): two GC9A01 eyes react to eye-command frames, and a water
// sensor at the bottom of the jar latches a leak alarm. In CAL_IDLE the receiver reports
// its input noise over the radio every 10 s, so the phone page shows it without USB.
// CAL_IDLE / CAL_RUNNING: radio ON (ESP-NOW, channel 6) only for calibration control.
// Enter CAL_IDLE by holding BOOT >=3 s, holding a magnet at the reed switch >=3 s (PZ034 and
// later; reed between D27 and GND), USB 'c', or the acoustic wake frame (0xCA11).
// While a calibration job runs, the RX transmits only inside control exchanges, never
// during an acoustic capture or listening window.
constexpr uint32_t Role=2;
Preferences freqPrefs,timePrefs;
cal::Profile freq,freqPending;
tim::Timing timing,timingPending;
wl::Packet reply;bool gotReply=false;
uint32_t session=0,sequence=0,lastPeer=0,framesIn=0,framesOut=0,textDropped=0,peerFreq=0,peerTiming=0;
uint8_t txMac[6]={};bool txKnown=false,radio=false,measuring=false,cancelled=false;
// Radio silence covers each capture/listening window only. Leaving a window sends a
// keep-alive at once, so back-to-back windows never exceed the TX's 5 s link timeout.
void sendHello();
struct Quiet {Quiet(){measuring=true;}~Quiet(){measuring=false;sendHello();}};
int lastRpc=0;
wl::State state=wl::Listen;const char* phase="BOOT";const char* reason="NONE";
uint32_t idleSince=0,lastHello=0,lastIdentity=0,progressDone=0,progressTotal=0;
bool beginRequested=false;int lastResult=-1;
wl::Options options;uint32_t lastBeginSeq=0,lastBeginSession=0,lastBeginResult=1;
bool listenMeasuring=false;
// CAL_IDLE ends by itself: 15 s after a passing job that left a usable calibration
// (back to LISTEN, radio off), otherwise after 3 minutes.
constexpr uint32_t IdleLong=180000,IdleAfterPass=15000;uint32_t idleLimit=IdleLong;

// ---------- ADC and blind acoustic decoding ----------
tim::Engine engine;
uint32_t overruns=0,badChannel=0,clipped=0;uint64_t sampleCount=0,adcStartedUs=0;
uint16_t capture[cal::Samples];unsigned captured=0;bool collecting=false;
// USB 'n': 3 s quiet-noise check in the current state (radio on or off) for A/B comparisons.
bool noiseCheck=false;double ncSum=0,ncSq=0;uint32_t ncN=0,ncClip=0;
// USB 'r': raw ADC snapshot for before/after visuals. Consecutive samples are held in up to
// RawChunks blocks of RawChunk samples (about 2 s in total), then sent as CRC-checked hex.
constexpr uint32_t RawChunk=16384,RawChunks=4;
uint16_t* rawBlock[RawChunks]={};uint32_t rawWant=0,rawGot=0,rawGaps=0;
float rateEstimate(){const double s=(esp_timer_get_time()-adcStartedUs)/1e6;return s>1?float(sampleCount/s):0;}
struct Seen {tim::Detection d;uint32_t endMs;};
Seen heard[8];unsigned heardCount=0;bool listening=false;uint32_t stray=0,strayWeak=0;
// LISTEN statistics, reported when the radio next turns on.
uint32_t listenFrames=0,listenWeak=0,listenOther=0,listenStart=0;uint16_t lastPayloads[5]={};bool listenReady=false;
uint32_t blinkStart=0;bool blinking=false;
int pendingEye=-1;bool pendingRadioWake=false;   // set while decoding, acted on in service()

// ---------- eyes and leak sensor (wiring: schematics/jar.svg) ----------
constexpr int PinSck=18,PinMosi=23,PinDc=16,PinRst=17,PinCsLeft=5,PinCsRight=19;
constexpr int PinLeakPower=25,PinLeakSense=33;
// Hold-to-toggle inputs, both active low: BOOT, and a reed switch from D27 to GND that a magnet
// outside the sealed jar closes.
constexpr int PinReed=27;
// BOOT button and magnet switch: acting once when held for 3 s (not on release), ignoring
// openings shorter than 250 ms (a reed switch at the edge of the field flickers), and doing
// nothing more until released. Edges are counted for diagnosis.
struct HoldInput {int pin;const char* via;bool held,fired;uint32_t since,lastLow,edges;bool last;};
HoldInput holdInputs[2]={{0,"BOOT",false,false,0,0,0,false},{PinReed,"MAGNET",false,false,0,0,0,false}};
constexpr uint32_t HoldMs=3000,ReleaseMs=250;
constexpr int32_t DisplaySpiHz=40000000;           // lower to 20000000 if the picture shows glitches
constexpr uint8_t DisplayRotation[2]={0,0};        // 0-3, a quarter turn per step, per eye
constexpr bool DisplayIps=true;                    // swap if the colours come out inverted
constexpr bool EyeBrows=true;                      // false = plain eyes as in PZ027-PZ034
Arduino_DataBus* eyeBus[2]={new Arduino_ESP32SPI(PinDc,PinCsLeft,PinSck,PinMosi,GFX_NOT_DEFINED,VSPI),
                            new Arduino_ESP32SPI(PinDc,PinCsRight,PinSck,PinMosi,GFX_NOT_DEFINED,VSPI)};
// Both displays share RST: only the left one pulses it, before either is initialised.
Arduino_GFX* eyeGfx[2]={new Arduino_GC9A01(eyeBus[0],PinRst,DisplayRotation[0],DisplayIps),
                        new Arduino_GC9A01(eyeBus[1],GFX_NOT_DEFINED,DisplayRotation[1],DisplayIps)};
eye::Controller eyes;eye::Pose drawn[2];eye::Rect drawnBox[2];bool eyesReady=false;uint32_t lastEyeFrame=0,eyeFrameMaxUs=0,eyeFrames=0,eyePaintUs=0,eyeSendUs=0,eyePixels=0;
uint16_t eyeBand[eye::Size*16];
// Checksum of what each display row shows, so unchanged rows are not sent again.
uint32_t eyeRowSum[2][eye::Size];bool eyeTestPending=false,eyeKeyNext=false;
void eyesForget(){for(int s=0;s<2;++s){drawn[s].bright=-1;drawnBox[s]=eye::Rect(0,0,eye::Size,eye::Size);
  for(auto& v:eyeRowSum[s])v=0xFFFFFFFFu;}}
bool leakLatched=false;uint8_t leakHits=0;uint32_t lastLeakCheck=0;

// ---------- radio ----------
struct Msg {uint8_t mac[6];uint8_t len;uint8_t data[250];};
QueueHandle_t inbox;
void onRecv(const uint8_t* mac,const uint8_t* data,int len){
  if(len<=0||len>250)return;Msg m;memcpy(m.mac,mac,6);m.len=uint8_t(len);memcpy(m.data,data,len);xQueueSend(inbox,&m,0);
}
constexpr unsigned TextSlots=48;char textQ[TextSlots][220];unsigned tqHead=0,tqCount=0;uint32_t textSeq=0;
void queueText(const char* s){
  if(!radio)return;
  if(tqCount==TextSlots){++textDropped;tqHead=(tqHead+1)%TextSlots;--tqCount;}
  char* slot=textQ[(tqHead+tqCount)%TextSlots];strncpy(slot,s,219);slot[219]=0;++tqCount;
}
void logLine(bool mirror,const char* fmt,va_list args){
  char b[600];vsnprintf(b,sizeof(b),fmt,args);
  char line[640];snprintf(line,sizeof(line),"%s;LOGCRC=%08lX",b,(unsigned long)cal::crc32(b,strlen(b)));
  Serial.println(line);if(mirror)queueText(line);
}
void logf(const char* fmt,...){va_list a;va_start(a,fmt);logLine(false,fmt,a);va_end(a);}  // USB only
void logr(const char* fmt,...){va_list a;va_start(a,fmt);logLine(true,fmt,a);va_end(a);}   // USB + web page
bool quiet(){return measuring;}
void addPeer(const uint8_t* mac){
  if(esp_now_is_peer_exist(mac))return;
  esp_now_peer_info_t p={};memcpy(p.peer_addr,mac,6);p.channel=wl::Channel;p.ifidx=WIFI_IF_STA;p.encrypt=false;esp_now_add_peer(&p);
}
bool radioOn(){
  if(radio)return true;
  WiFi.mode(WIFI_STA);WiFi.disconnect();WiFi.setSleep(false);
  esp_wifi_set_promiscuous(true);esp_wifi_set_channel(wl::Channel,WIFI_SECOND_CHAN_NONE);esp_wifi_set_promiscuous(false);
  if(esp_now_init()!=ESP_OK){WiFi.mode(WIFI_OFF);logf("EVENT=RADIO_FAILED");return false;}
  esp_now_register_recv_cb(onRecv);
  const uint8_t broadcast[6]={255,255,255,255,255,255};addPeer(broadcast);
  radio=true;txKnown=false;tqHead=tqCount=0;logr("EVENT=RADIO_ON");return true;
}
void radioOff(){
  if(!radio)return;
  esp_now_deinit();WiFi.disconnect(true);WiFi.mode(WIFI_OFF);radio=false;txKnown=false;tqHead=tqCount=0;
  logf("EVENT=RADIO_OFF");
}
void sendRaw(const void* d,size_t n){
  if(!radio)return;const uint8_t broadcast[6]={255,255,255,255,255,255};
  esp_now_send(txKnown?txMac:broadcast,(const uint8_t*)d,n);
}
void send(wl::Packet p){p.role=Role;p.seal();sendRaw(&p,sizeof(p));++framesOut;}
void flushText(){
  if(!radio||!txKnown||quiet())return;
  for(unsigned n=0;tqCount&&n<6;++n){
    wl::Text t;t.role=Role;t.seq=++textSeq;t.set(textQ[tqHead]);t.seal();
    if(esp_now_send(txMac,(const uint8_t*)&t,sizeof(t))!=ESP_OK)break;
    tqHead=(tqHead+1)%TextSlots;--tqCount;
  }
}

// ---------- persistent records ----------
template<class T> bool readRec(Preferences& p,const char* key,T& r){r=T{};return p.getBytesLength(key)==sizeof(r)&&p.getBytes(key,&r,sizeof(r))==sizeof(r)&&r.valid();}
template<class T> bool saveRec(Preferences& p,const char* key,const T& r){
  if(!r.valid()||p.putBytes(key,&r,sizeof(r))!=sizeof(r))return false;T c;return readRec(p,key,c)&&memcmp(&r,&c,sizeof(r))==0;
}
template<class T> bool commitRec(Preferences& p,T& active,const T& pending){
  if(!pending.valid())return false;
  if(active.valid()&&!saveRec(p,"previous",active))return false;
  if(!saveRec(p,"active",pending))return false;active=pending;return true;
}
bool timingUsable(){return freq.valid()&&timing.valid()&&timing.profile==freq.id&&timing.f0==freq.f0&&timing.f1==freq.f1;}

const char* stateName(){return state==wl::Listen?"LISTEN":state==wl::CalIdle?"CAL_IDLE":"CAL_RUNNING";}
void identity(){
  Serial.printf("FIRMWARE=%s;BOARD_ID=%012llX;ROLE=RX;MODE=WIFI_CONTROL;STATE=%s;RADIO=%s;UPTIME_MS=%lu;PHASE=%s;PEER_MS=%lu;WIRE_RX=%lu;WIRE_TX=%lu;"
    "PROFILE=%08lX;F0=%lu;F1=%lu;TIMING=%08lX;SYMBOL_MS=%lu;TIMING_USABLE=%d;PEER_PROFILE=%08lX;PEER_TIMING=%08lX;HEARD=%lu;"
    "SAMPLE_HZ=%.1f;OV=%lu;CLIP=%lu;TEXT_DROPPED=%lu;LISTEN_NOISE=%.0f;EYES=%s;EYE_FRAMES=%lu;EYE_MAX_MS=%.1f;EYE_PAINT_MS=%lu;EYE_SEND_MS=%lu;EYE_PIXELS=%lu;LEAK=%d;REED=%d;REED_EDGES=%lu;COMMANDS_ENABLED=0\n",
    FIRMWARE_CODE,(unsigned long long)ESP.getEfuseMac(),stateName(),radio?"ON":"OFF",(unsigned long)millis(),phase,
    (unsigned long)(lastPeer?millis()-lastPeer:0xffffffff),(unsigned long)framesIn,(unsigned long)framesOut,
    (unsigned long)(freq.valid()?freq.id:0),(unsigned long)freq.f0,(unsigned long)freq.f1,(unsigned long)(timing.valid()?timing.id:0),
    (unsigned long)timing.symbolMs,timingUsable(),(unsigned long)peerFreq,(unsigned long)peerTiming,(unsigned long)listenFrames,
    rateEstimate(),(unsigned long)overruns,(unsigned long)clipped,(unsigned long)textDropped,state==wl::Listen?engine.noise():0.f,
    !eyesReady?"OFF":eyes.mood()==eye::Asleep?"ASLEEP":eyes.mood()==eye::Awake?"AWAKE":eyes.mood()==eye::Calib?"CALIB":"ALARM",(unsigned long)eyeFrames,eyeFrameMaxUs/1000.f,(unsigned long)(eyePaintUs/1000),(unsigned long)(eyeSendUs/1000),(unsigned long)eyePixels,leakLatched,digitalRead(PinReed)==LOW,(unsigned long)holdInputs[1].edges);
  eyeFrameMaxUs=0;eyeFrames=0;eyePaintUs=0;eyeSendUs=0;eyePixels=0;   // per report
}

void enterListen(){
  radioOff();state=wl::Listen;listenReady=false;listenMeasuring=false;listenStart=millis();engine.setNoise(0);
  phase=timingUsable()?"LISTEN_BASELINE":"LISTEN_NO_PROFILE";
  logf("EVENT=LISTEN;PROFILE=%08lX;TIMING=%08lX;SYMBOL_MS=%lu;USABLE=%d",(unsigned long)freq.id,(unsigned long)timing.id,(unsigned long)timing.symbolMs,timingUsable());
}
uint32_t lastAutoNoise=0;
void enterCalIdle(const char* via){
  if(state!=wl::Listen)return;
  state=wl::CalIdle;idleSince=millis();lastAutoNoise=idleSince;idleLimit=IdleLong;phase="CAL_IDLE";lastResult=-1;beginRequested=false;
  listenReady=false;listenMeasuring=false;engine.setNoise(0);
  if(!radioOn()){enterListen();return;}
  logr("EVENT=CAL_MODE;VIA=%s;LISTEN_FRAMES=%lu;LISTEN_WEAK=%lu;LISTEN_OTHER=%lu;LAST=%04X,%04X,%04X,%04X,%04X",via,
       (unsigned long)listenFrames,(unsigned long)listenWeak,(unsigned long)listenOther,
       lastPayloads[0],lastPayloads[1],lastPayloads[2],lastPayloads[3],lastPayloads[4]);
}

// After a DMA ring overflow this ADC driver reports an error on every later read until it
// is restarted (found 13 October 2026: PZ025's raw dump overflowed the ring and left the
// receiver deaf until reboot). Restart it and never join audio across the gap.
void adcRecover(){
  ++overruns;++rawGaps;adc_digi_stop();adc_digi_start();
  adcStartedUs=esp_timer_get_time();sampleCount=0;engine.restart();collecting=false;
}
void adcPump(){
  // Drain everything that is waiting, so slow callers (long serial lines) cannot let the
  // 32 kB ring overflow: up to 24 kB per call, about 0.38 s of audio.
  uint8_t b[1024];
  for(unsigned pass=0;pass<24;++pass){
    uint32_t n=0;const esp_err_t e=adc_digi_read_bytes(b,sizeof(b),&n,0);
    if(e==ESP_ERR_TIMEOUT)break;
    if(e!=ESP_OK){adcRecover();return;}
    for(uint32_t i=0;i+1<n;i+=2){const uint16_t w=b[i]|(uint16_t(b[i+1])<<8);++sampleCount;
      if((w>>12)!=6){++badChannel;++rawGaps;engine.restart();continue;}
      const uint16_t v=w&4095;if(v<16||v>4079)++clipped;
      if(rawGot<rawWant){rawBlock[rawGot/RawChunk][rawGot%RawChunk]=v;++rawGot;}
      if(noiseCheck){ncSum+=v;ncSq+=double(v)*v;++ncN;if(v<16||v>4079)++ncClip;}
      if(collecting){capture[captured++]=v;if(captured==cal::Samples)collecting=false;}
      engine.push(v);
    }
    if(n<sizeof(b))break;
  }
  tim::Detection d;
  while(engine.pop(d)){
    const uint32_t endMs=millis()-uint32_t(lroundf(d.lagBlocks*engine.blockMs()));
    logf("DETECT;SESSION=%08lX;STATE=%s;SYMBOL_MS=%u;END_MS=%lu;PAYLOAD=%04X;SCORE=%.3f;MARGIN=%.3f;ENERGY=%.1f;WEAK=%u;LISTENING=%d",
         (unsigned long)session,stateName(),d.symbolMs,(unsigned long)endMs,d.payload,d.score,d.minMargin,d.minEnergy,d.weak,listening);
    if(state==wl::Listen){
      if(d.symbolMs!=timing.symbolMs){++listenOther;continue;}
      if(d.weak){++listenWeak;continue;}
      if(d.payload==wl::WakePayload){logf("EVENT=WAKE_FRAME");pendingRadioWake=true;continue;}
      ++listenFrames;for(int k=4;k>0;--k)lastPayloads[k]=lastPayloads[k-1];lastPayloads[0]=d.payload;
      blinkStart=millis();blinking=true;
      unsigned errs=0;const int cmd=wl::eyeCommand(d.payload,&errs);if(cmd>=0)pendingEye=cmd;
      logf("RX_FRAME;PAYLOAD=%04X;COUNT=%lu;SCORE=%.3f;MARGIN=%.3f;EYE=%s;EYE_BIT_ERRORS=%d",d.payload,(unsigned long)listenFrames,
           d.score,d.minMargin,cmd>=0?eye::cmdName(cmd):"NONE",cmd>=0?int(errs):-1);
    } else if(listening){if(heardCount<8)heard[heardCount++]={d,endMs};}
    else if(d.weak)++strayWeak;else ++stray;
  }
}
void startAdc(){
  adc_digi_init_config_t init={};init.max_store_buf_size=32768;init.conv_num_each_intr=256;init.adc1_chan_mask=1<<6;
  adc_digi_pattern_config_t pattern={};pattern.atten=ADC_ATTEN_DB_11;pattern.channel=6;pattern.unit=0;pattern.bit_width=12;
  adc_digi_configuration_t conf={};conf.conv_limit_en=true;conf.conv_limit_num=250;conf.pattern_num=1;conf.adc_pattern=&pattern;
  conf.sample_freq_hz=32000;conf.conv_mode=ADC_CONV_SINGLE_UNIT_1;conf.format=ADC_DIGI_OUTPUT_FORMAT_TYPE1;
  if(adc_digi_initialize(&init)!=ESP_OK||adc_digi_controller_configure(&conf)!=ESP_OK||adc_digi_start()!=ESP_OK){
    Serial.println("FATAL=ADC_INIT");while(true)delay(1000);
  }
  adcStartedUs=esp_timer_get_time();
}

void handle(const Msg& m){
  if(m.len!=sizeof(wl::Packet))return;
  wl::Packet p;memcpy(&p,m.data,sizeof(p));if(!p.valid()||p.role!=1)return;
  lastPeer=millis();++framesIn;
  if(!txKnown){memcpy(txMac,m.mac,6);addPeer(txMac);txKnown=true;logr("EVENT=TX_LINKED;MAC=%02X:%02X:%02X:%02X:%02X:%02X",m.mac[0],m.mac[1],m.mac[2],m.mac[3],m.mac[4],m.mac[5]);}
  if(p.op==wl::Hello){peerFreq=p.b;peerTiming=p.c;return;}
  if(p.op&wl::Ack){if(p.session==session&&p.seq==sequence){reply=p;gotReply=true;}return;}
  wl::Packet r=p;r.op|=wl::Ack;r.a=1;
  if(p.op==wl::Begin){
    if(p.seq==lastBeginSeq&&p.session==lastBeginSession)r.a=lastBeginResult;
    else{
      wl::Options o;o.kind=p.a;o.frames=p.b;o.mask=p.c;o.silent=p.d;
      if(state==wl::CalIdle&&!beginRequested&&o.valid()){options=o;beginRequested=true;r.a=0;}
      lastBeginSeq=p.seq;lastBeginSession=p.session;lastBeginResult=r.a;
    }
  } else if(p.op==wl::Abort){cancelled=true;r.a=0;}
  else if(p.op==wl::Release){if(state==wl::CalIdle){r.a=0;send(r);enterListen();return;}}
  send(r);
}

void sendHello(){
  if(!radio)return;
  wl::Packet h;h.op=wl::Hello;h.a=state;h.b=freq.valid()?freq.id:0;h.c=timing.valid()?timing.id:0;h.d=(progressDone<<16)|(progressTotal&0xffff);
  send(h);lastHello=millis();
}
void noiseReport(const char* source);
// Status LED: kept running during the blocking noise report as well.
void ledTick(uint32_t now){
  bool led=false;
  if(state==wl::Listen){if(blinking){const uint32_t e=now-blinkStart;if(e>=360)blinking=false;else led=e%120<60;}}
  else if(state==wl::CalRunning)led=(now/125)%2;
  else if(lastResult==1)led=(now%2000)<100||(now%2000>=200&&now%2000<300);
  else if(lastResult==0)led=(now%2000)<600;
  else led=(now%1000)<100;
  digitalWrite(2,led?HIGH:LOW);
}
void rawSnapshot();
// A frame is probably arriving: its energy is well above the listen floor.
bool signalPresent(){return state==wl::Listen&&engine.noise()>0&&engine.lastWindow()>4*engine.noise();}
// Draws the part of one eye that changed, in bands of 16 rows; audio keeps flowing in between.
// Eye drawing runs in its own task on core 0, which is idle while the radio is off, so
// the audio path on core 1 never waits for the displays. Core 1 publishes the wanted
// poses; the task draws the newest ones. Only the task touches the displays after setup.
portMUX_TYPE eyeMux=portMUX_INITIALIZER_UNLOCKED;
eye::Pose eyeWant[2],eyeAsked[2];volatile bool eyeWantNew=false,eyePause=false,eyeBusy=false,eyeTestReq=false;
// Redraws the area that can have changed on the listed displays (both when the two eyes
// look identical). Rows whose content is unchanged are skipped; changed rows go out in
// runs of up to 16.
void drawRows(const eye::Pose& p,int painterSide,const int* sides,int n){
  eye::Rect r=eye::bounds(p,eyes.look);const eye::Rect box=r;
  for(int k=0;k<n;++k)r=eye::unite(r,drawnBox[sides[k]]);
  if(!r.empty()){
    const eye::Painter painter(p,eyes.look,painterSide);
    const int w=r.x1-r.x0;int runStart=-1,runRows=0;
    auto flush=[&](){if(runRows){const uint32_t t0=micros();for(int k=0;k<n;++k)eyeGfx[sides[k]]->draw16bitRGBBitmap(r.x0,runStart,eyeBand,w,runRows);
      eyeSendUs+=micros()-t0;eyePixels+=uint32_t(w*runRows*n);runRows=0;}};
    for(int y=r.y0;y<r.y1;++y){
      uint16_t* row=eyeBand+runRows*w;const uint32_t tp=micros();painter.row(y,r.x0,w,row);eyePaintUs+=micros()-tp;
      uint32_t h=2166136261u^uint32_t(r.x0<<16|w);for(int i=0;i<w;++i)h=(h^row[i])*16777619u;
      bool changed=false;for(int k=0;k<n;++k)changed|=h!=eyeRowSum[sides[k]][y];
      if(!changed){flush();continue;}
      for(int k=0;k<n;++k)eyeRowSum[sides[k]][y]=h;
      if(!runRows)runStart=y;
      if(++runRows==16)flush();
    }
    flush();
  }
  for(int k=0;k<n;++k){drawn[sides[k]]=p;drawnBox[sides[k]]=box;}
}
void drawEyes(const eye::Pose p[2]){
  static const int both[2]={0,1},left[1]={0},right[1]={1};
  // The eyes differ only through the lid slant (inner corner); otherwise draw once for both.
  if(eye::same(p[0],p[1])&&p[0].tilt==0&&p[0].browTilt==0){if(!eye::same(p[0],drawn[0])||!eye::same(p[1],drawn[1]))drawRows(p[0],0,both,2);return;}
  if(!eye::same(p[0],drawn[0]))drawRows(p[0],0,left,1);
  if(!eye::same(p[1],drawn[1]))drawRows(p[1],1,right,1);
}
// USB 't': fills the left eye red and the right eye green for 1.5 s each, then redraws.
void eyeTest(){
  eyeGfx[0]->fillScreen(0xF800);vTaskDelay(pdMS_TO_TICKS(1500));
  eyeGfx[0]->fillScreen(0);eyeGfx[1]->fillScreen(0x07E0);vTaskDelay(pdMS_TO_TICKS(1500));
  eyeGfx[1]->fillScreen(0);eyesForget();
}
void eyeTask(void*){
  for(;;){
    if(eyeTestReq){eyeBusy=true;eyeTest();eyeTestReq=false;eyeBusy=false;
      portENTER_CRITICAL(&eyeMux);eyeWantNew=true;portEXIT_CRITICAL(&eyeMux);continue;}   // redraw the latest poses
    eye::Pose p[2];bool go=false;
    portENTER_CRITICAL(&eyeMux);
    if(eyeWantNew&&!eyePause){p[0]=eyeWant[0];p[1]=eyeWant[1];eyeWantNew=false;go=true;eyeBusy=true;}
    portEXIT_CRITICAL(&eyeMux);
    if(!go){vTaskDelay(1);continue;}
    const uint32_t t0=micros();drawEyes(p);const uint32_t us=micros()-t0;
    if(us>eyeFrameMaxUs)eyeFrameMaxUs=us;++eyeFrames;eyeBusy=false;
  }
}
void eyesTick(uint32_t now){
  if(!eyesReady)return;
  if(leakLatched)eyes.setMood(eye::Alarm,now);
  else if(state!=wl::Listen)eyes.setMood(eye::Calib,now);
  if(pendingEye>=0){logf("EVENT=EYE_COMMAND;CMD=%s",eye::cmdName(pendingEye));eyes.command(pendingEye,now);pendingEye=-1;}
  eyePause=state==wl::CalRunning;    // no display traffic while calibration measures
  if(eyePause)return;
  if(eyeTestPending){eyeTestPending=false;logf("EYE_TEST;LEFT=RED;RIGHT=GREEN");eyeTestReq=true;}
  {const bool waiting=eyes.wakePending();eyes.tick(now,!signalPresent());
   if(waiting&&!eyes.wakePending())logf("EVENT=EYE_DELAYED_WAKE");}
  if(uint32_t(now-lastEyeFrame)<30)return;
  const eye::Pose a=eyes.pose(0,now),b=eyes.pose(1,now);
  if(eye::same(a,eyeAsked[0])&&eye::same(b,eyeAsked[1]))return;
  portENTER_CRITICAL(&eyeMux);eyeWant[0]=a;eyeWant[1]=b;eyeWantNew=true;portEXIT_CRITICAL(&eyeMux);
  eyeAsked[0]=a;eyeAsked[1]=b;lastEyeFrame=now;
}
// Water sensor: powered for 0.3 ms every 100 ms; three wet readings in a row (about 0.3 s)
// latch the alarm. Checks pause while a frame seems to be arriving and during the capture
// windows of a calibration, never for longer than those windows.
constexpr uint32_t LeakCheckMs=100;constexpr uint8_t LeakHitsNeeded=3;
bool leakWet(){digitalWrite(PinLeakPower,HIGH);delayMicroseconds(300);const bool wet=digitalRead(PinLeakSense)==HIGH;digitalWrite(PinLeakPower,LOW);return wet;}
void leakTick(uint32_t now){
  if(leakLatched||uint32_t(now-lastLeakCheck)<LeakCheckMs)return;
  if(quiet()||listening||signalPresent())return;
  lastLeakCheck=now;leakHits=leakWet()?leakHits+1:0;
  if(leakHits>=LeakHitsNeeded){leakLatched=true;logr("EVENT=LEAK;LATCHED=1;UPTIME_MS=%lu",(unsigned long)now);}
}
void service(){
  adcPump();
  Msg m;while(xQueueReceive(inbox,&m,0)==pdTRUE)handle(m);
  const uint32_t now=millis();
  while(Serial.available()){
    const char c=Serial.read();
    // USB 'e' then a..n: one eye command, for bench tests (single letters clash with c, l, n).
    if(eyeKeyNext){eyeKeyNext=false;if(c>='a'&&c<'a'+int(eye::CmdCount))pendingEye=c-'a';continue;}
    if(c=='e'||c=='E'){eyeKeyNext=true;continue;}
    if(c=='?')identity();
    if(c=='c'||c=='C')enterCalIdle("USB");
    if(c=='l'||c=='L'){if(state==wl::CalIdle)enterListen();}
    if(c=='x'||c=='X')cancelled=true;
    if((c=='n'||c=='N')&&state!=wl::CalRunning&&!noiseCheck&&!rawWant)noiseReport("USB");
    if(c=='t'||c=='T')eyeTestPending=true;
    if(c=='w'||c=='W'){const bool wet=leakWet();logf("LEAK_CHECK;WET=%d;LATCHED=%d",wet,leakLatched);}
    if((c=='r'||c=='R')&&state!=wl::CalRunning&&!noiseCheck&&!rawWant)rawSnapshot();
    if(c>='1'&&c<='3'&&state==wl::CalIdle&&!beginRequested){options=wl::Options{};options.kind=uint32_t(c-'0');beginRequested=true;}
  }
  for(auto& b:holdInputs){
    const bool low=digitalRead(b.pin)==LOW;if(low!=b.last){b.last=low;++b.edges;}
    if(low){b.lastLow=now;if(!b.held){b.held=true;b.since=now;}}
    else if(b.held&&uint32_t(now-b.lastLow)>=ReleaseMs){b.held=false;b.fired=false;}
    if(b.held&&!b.fired&&uint32_t(now-b.since)>=HoldMs){
      b.fired=true;logr("EVENT=HOLD;VIA=%s;MS=%lu;EDGES=%lu",b.via,(unsigned long)(now-b.since),(unsigned long)b.edges);
      if(state==wl::Listen)enterCalIdle(b.via);else if(state==wl::CalIdle)enterListen();else cancelled=true;}
  }
  if(!quiet()&&uint32_t(now-lastHello)>=500)sendHello();
  flushText();
  if(uint32_t(now-lastIdentity)>=5000&&!quiet()){identity();lastIdentity=now;}
  if(pendingRadioWake){pendingRadioWake=false;enterCalIdle("ACOUSTIC_WAKE");}
  // First automatic noise report 10 s after entering calibration mode, then every 10 s.
  if(state==wl::CalIdle&&!beginRequested&&!noiseCheck&&!rawWant&&int32_t(millis()-lastAutoNoise)>=10000){lastAutoNoise=millis();noiseReport("AUTO");}
  leakTick(now);eyesTick(now);
  if(state==wl::CalIdle&&!beginRequested&&int32_t(millis()-idleSince)>int32_t(idleLimit)){
    logr("%s",idleLimit==IdleAfterPass?"EVENT=AUTO_LISTEN":"EVENT=CAL_IDLE_TIMEOUT");delay(50);flushText();enterListen();}
  if(state==wl::Listen&&!listenReady&&timingUsable()&&uint32_t(now-listenStart)>=300&&rateEstimate()>0){
    if(!listenMeasuring){engine.configure(rateEstimate(),freq.f0,freq.f1);engine.beginFloor();listenMeasuring=true;}
    else if(engine.floorReady()){listenMeasuring=false;listenReady=true;phase="LISTENING";
      logf("EVENT=LISTEN_READY;NOISE=%.3f;SYMBOL_MS=%lu;FLOOR=ROLLING",engine.noise(),(unsigned long)timing.symbolMs);
      if(eyesReady)eyes.setMood(eye::Awake,now);}
  }
  ledTick(now);delay(1);
}

// Broadband mean/RMS of raw ADC samples plus the detector's mean 4 ms window energy at
// both saved tones (same statistic as the timing baseline). Radio state unchanged. While
// LISTEN is running its rolling floor, the measurement rides along and changes nothing.
void noiseReport(const char* source){
  if(!freq.valid()||rateEstimate()<=0){Serial.println("NOISE_CHECK;ERROR=NO_PROFILE");return;}
  const bool live=state==wl::Listen&&engine.floorActive();
  if(!live)engine.configure(rateEstimate(),freq.f0,freq.f1);
  engine.beginNoise();
  ncSum=ncSq=0;ncN=ncClip=0;const uint32_t ov0=overruns;noiseCheck=true;
  const uint32_t t=millis();while(uint32_t(millis()-t)<3000){adcPump();Msg m;while(xQueueReceive(inbox,&m,0)==pdTRUE)handle(m);flushText();ledTick(millis());
    if(radio&&uint32_t(millis()-lastHello)>=500)sendHello();delay(1);}
  noiseCheck=false;const float window=engine.endNoise();
  if(!live){engine.setNoise(0);if(state==wl::Listen){listenReady=false;listenMeasuring=false;}}
  const double mean=ncN?ncSum/ncN:0,rms=ncN?sqrt(fmax(0,ncSq/ncN-mean*mean)):0;
  logr("NOISE_CHECK;STATE=%s;RADIO=%s;SAMPLES=%lu;MEAN=%.1f;RMS=%.2f;WINDOW_NOISE=%.1f;CLIP=%lu;OV=%lu;LISTEN_NOISE=%.1f;SOURCE=%s",stateName(),radio?"ON":"OFF",
       (unsigned long)ncN,mean,rms,window,(unsigned long)ncClip,(unsigned long)(overruns-ov0),live?engine.noise():0.f,source);
}
// Raw snapshot: nothing in the receiver's state is changed; decoding keeps running.
void rawIdle(){adcPump();Msg m;while(xQueueReceive(inbox,&m,0)==pdTRUE)handle(m);flushText();
  if(radio&&uint32_t(millis()-lastHello)>=500)sendHello();}
void rawSnapshot(){
  uint32_t blocks=0;
  while(blocks<RawChunks&&(rawBlock[blocks]=(uint16_t*)malloc(RawChunk*sizeof(uint16_t))))++blocks;
  if(!blocks){Serial.println("RAW;ERROR=NO_MEMORY");return;}
  rawGot=0;rawGaps=0;rawWant=blocks*RawChunk;
  const uint32_t t=millis();while(rawGot<rawWant&&uint32_t(millis()-t)<5000){rawIdle();delay(1);}
  const uint32_t n=rawGot,gaps=rawGaps;rawWant=0;rawGot=0;
  double sum=0,sq=0;uint32_t clip=0;
  for(uint32_t i=0;i<n;++i){const uint16_t v=rawBlock[i/RawChunk][i%RawChunk];sum+=v;sq+=double(v)*v;if(v<16||v>4079)++clip;}
  const double mean=n?sum/n:0,rms=n?sqrt(fmax(0,sq/n-mean*mean)):0;
  logf("RAW_BEGIN;N=%lu;RATE=%.1f;STATE=%s;RADIO=%s;MEAN=%.1f;RMS=%.2f;CLIP=%lu;GAPS=%lu;LISTEN_NOISE=%.1f;PROFILE=%08lX;F0=%lu;F1=%lu;SYMBOL_MS=%lu;UPTIME_MS=%lu",
       (unsigned long)n,rateEstimate(),stateName(),radio?"ON":"OFF",mean,rms,(unsigned long)clip,(unsigned long)gaps,
       state==wl::Listen?engine.noise():0.f,(unsigned long)(freq.valid()?freq.id:0),(unsigned long)freq.f0,(unsigned long)freq.f1,
       (unsigned long)timing.symbolMs,(unsigned long)millis());
  static const char digits[]="0123456789ABCDEF";uint32_t lines=0;
  for(uint32_t off=0;off<n;off+=64){
    const uint32_t count=n-off<64?n-off:64;uint8_t bytes[128];char hex[257];
    for(uint32_t k=0;k<count;++k){const uint16_t v=rawBlock[(off+k)/RawChunk][(off+k)%RawChunk];bytes[2*k]=uint8_t(v);bytes[2*k+1]=uint8_t(v>>8);}
    for(uint32_t k=0;k<2*count;++k){hex[2*k]=digits[bytes[k]>>4];hex[2*k+1]=digits[bytes[k]&15];}
    hex[4*count]=0;
    Serial.printf("RAW;OFFSET=%lu;HEX=%s;CRC=%08lX\n",(unsigned long)off,hex,(unsigned long)cal::crc32(bytes,2*count));
    ++lines;rawIdle();
  }
  logf("RAW_END;N=%lu;LINES=%lu",(unsigned long)n,(unsigned long)lines);
  for(uint32_t b=0;b<blocks;++b){free(rawBlock[b]);rawBlock[b]=nullptr;}
}
int rpc(uint32_t op,uint32_t a=0,uint32_t b=0,uint32_t c=0,uint32_t d=0){
  wl::Packet p;p.op=op;p.session=session;p.seq=++sequence;p.a=a;p.b=b;p.c=c;p.d=d;
  for(unsigned retry=0;retry<5;++retry){gotReply=false;send(p);const uint32_t t=millis();
    while(uint32_t(millis()-t)<300){service();if(gotReply&&reply.op==(op|wl::Ack))return lastRpc=int(reply.a);
      if(cancelled&&op!=wl::Finish)return lastRpc=-1;}
  }
  return lastRpc=-1;
}
bool pauseMs(uint32_t n){const uint32_t t=millis();while(uint32_t(millis()-t)<n){service();if(cancelled)return false;}return true;}

// ---------- frequency calibration (PZ013 procedure, radio control) ----------
bool getCapture(){captured=0;collecting=true;const uint32_t t=millis();
  while(collecting&&uint32_t(millis()-t)<500&&!cancelled)service();
  collecting=false;return captured==cal::Samples&&!cancelled;}
struct Health {float mean,rms;unsigned clip;};
Health health(){double s=0,ss=0;unsigned clip=0;for(auto v:capture){s+=v;ss+=double(v)*v;if(v<16||v>4079)++clip;}
  const double m=s/cal::Samples;return {(float)m,(float)sqrt(fmax(0,ss/cal::Samples-m*m)),clip};}
// Quiet captures: any clipping or an off-centre mean is a fault (floating wire, leak, hum).
bool healthy(const char* stage,unsigned hz){const auto h=health();const bool ok=h.clip==0&&h.mean>300&&h.mean<3700;
  if(!ok)logr("EVENT=BAD_ANALOG;STAGE=%s;HZ=%u;MEAN=%.1f;RMS=%.3f;CLIP=%u",stage,hz,h.mean,h.rms,h.clip);return ok;}
// Tone captures: an off-centre mean is still a fault; clipping alone means the tone is too loud.
bool centred(const char* stage,unsigned hz){const auto h=health();const bool ok=h.mean>300&&h.mean<3700;
  if(!ok)logr("EVENT=BAD_ANALOG;STAGE=%s;HZ=%u;MEAN=%.1f;RMS=%.3f;CLIP=%u",stage,hz,h.mean,h.rms,h.clip);return ok;}
cal::Summary summaries[cal::Count];uint32_t runOv,runBad;float rate=31744;
bool fail(const char* why){reason=why;return false;}
bool trial(unsigned idx,unsigned pass,unsigned ordinal){
  const unsigned hz=cal::frequency(idx);
  if(rpc(wl::Tone,0,0)!=0)return fail("LINK");
  {Quiet q;if(!pauseMs(90)||!getCapture())return fail("CANCELLED");}if(!healthy("QUIET_BEFORE_TONE",hz))return fail("BAD_ANALOG");
  const float bg=cal::amplitude(capture,cal::Samples,hz,rate);
  if(rpc(wl::Tone,hz,500)!=0)return fail("LINK");
  float lo=1e9,hi=0,mean=0,rms=0;unsigned clips=0;Quiet q;if(!pauseMs(30))return fail("CANCELLED");
  for(int k=0;k<3;++k){if(!getCapture())return fail("CANCELLED");const auto h=health();clips+=h.clip;mean+=h.mean;rms+=h.rms;
    if(!centred("TONE",hz))return fail("BAD_ANALOG");float a=cal::amplitude(capture,cal::Samples,hz,rate);if(a<lo)lo=a;if(a>hi)hi=a;}
  measuring=false;if(rpc(wl::Tone,0,0)!=0)return fail("LINK");
  // A clipped tone cannot be measured: the frequency is marked too loud and the sweep goes on.
  summaries[idx].add(lo,hi,bg);if(clips)++summaries[idx].loud;
  logf("TRIAL;SESSION=%08lX;PASS=%u;ORDER=%u;HZ=%u;NOISE=%.3f;MIN=%.3f;MAX=%.3f;MEAN=%.1f;RMS=%.3f;CLIP=%u;RATE=%.2f;OV=%lu",(unsigned long)session,pass,ordinal,hz,bg,lo,hi,mean/3,rms/3,clips,rate,(unsigned long)overruns);
  if(overruns!=runOv||badChannel!=runBad)return fail("ADC_HEALTH");
  return true;
}
bool frequencyCalibration(){
  session=esp_random()|1;sequence=0;phase="FREQ_BASELINE";runOv=overruns;runBad=badChannel;
  for(auto& s:summaries)s=cal::Summary{};
  logr("EVENT=CAL_START;SESSION=%08lX;SCOPE=FREQUENCY_CANDIDATE_NOT_COMMAND_QUALIFICATION;CONTROL=ESPNOW",(unsigned long)session);
  if(rpc(wl::Start,wl::KindFrequency)!=0)return fail("NO_PEER_ACK");
  if(rpc(wl::Tone,0,0)!=0||!pauseMs(250))return fail("LINK");
  const uint64_t n0=sampleCount;const int64_t us0=esp_timer_get_time();
  for(unsigned j=0;j<20;++j){
    const uint32_t t=millis();{Quiet q;if(!getCapture())return fail("CANCELLED");}if(!healthy("BASELINE",0))return fail("BAD_ANALOG");
    for(unsigned i=0;i<cal::Count;++i){const float a=cal::amplitude(capture,cal::Samples,cal::frequency(i),rate);if(a>summaries[i].noise)summaries[i].noise=a;}
    const auto h=health();logf("BASELINE;SESSION=%08lX;INDEX=%u;MEAN=%.1f;RMS=%.3f;CLIP=%u",(unsigned long)session,j,h.mean,h.rms,h.clip);
    while(uint32_t(millis()-t)<1000)if(!pauseMs(1))return fail("CANCELLED");
  }
  rate=float(double(sampleCount-n0)*1000000/(esp_timer_get_time()-us0));
  if(rate<31000||rate>32500||overruns!=runOv||badChannel!=runBad)return fail("ADC_HEALTH");
  phase="FREQ_SWEEP";progressDone=0;progressTotal=cal::Count*cal::Passes;
  for(unsigned pass=0;pass<cal::Passes;++pass){
    unsigned order[cal::Count];for(unsigned i=0;i<cal::Count;++i)order[i]=i;
    for(unsigned i=cal::Count-1;i>0;--i){unsigned j=esp_random()%(i+1);unsigned tmp=order[j];order[j]=order[i];order[i]=tmp;}
    for(unsigned j=0;j<cal::Count;++j){if(!trial(order[j],pass,j))return false;++progressDone;}
  }
  unsigned a=0,b=0,loudCount=0;const bool chosen=cal::choose(summaries,a,b);
  for(unsigned i=0;i<cal::Count;++i){const auto& s=summaries[i];if(s.loud)++loudCount;
    logr("SUMMARY;SESSION=%08lX;HZ=%u;MIN=%.3f;MAX=%.3f;NOISE=%.3f;SNR=%.3f;N=%u;PASS=%u;LOUD=%u",(unsigned long)session,cal::frequency(i),s.minAmp,s.maxAmp,s.noise,s.score(),s.trials,s.good(),s.loud);}
  if(!chosen){logr("EVENT=REJECT;REASON=NO_STABLE_PAIR;LOUD_FREQUENCIES=%u",loudCount);return fail(loudCount?"NO_PAIR_SOME_TOO_LOUD":"NO_STABLE_PAIR");}
  phase="FREQ_BURSTS";float worst[2]={1e9,1e9};
  for(unsigned k=0;k<30;++k){const unsigned side=esp_random()%2,idx=side?b:a,hz=cal::frequency(idx);
    if(rpc(wl::Tone,0,0)!=0||!pauseMs(100)||rpc(wl::Tone,hz,100)!=0)return fail("LINK");
    {Quiet q;if(!pauseMs(8)||!getCapture())return fail("CANCELLED");}
    if(!centred("BURST",hz))return fail("BAD_ANALOG");
    if(health().clip){logr("EVENT=TOO_LOUD;STAGE=BURST;HZ=%u;CLIP=%u",hz,health().clip);return fail("TOO_LOUD");}
    const float amp=cal::amplitude(capture,cal::Samples,hz,rate);if(amp<worst[side])worst[side]=amp;
    logf("BURST;SESSION=%08lX;INDEX=%u;HZ=%u;AMP=%.3f",(unsigned long)session,k,hz,amp);
    if(amp<8||amp<4*summaries[idx].noise||overruns!=runOv||badChannel!=runBad)return fail("BURST_CHECK");
  }
  if(rpc(wl::Tone,0,0)!=0)return fail("LINK");
  logr("BURSTS;SESSION=%08lX;F0=%u;MIN0=%.3f;F1=%u;MIN1=%.3f",(unsigned long)session,cal::frequency(a),worst[0],cal::frequency(b),worst[1]);
  cal::Profile p;p.id=session;p.f0=cal::frequency(a);p.f1=cal::frequency(b);
  p.amp0=(uint32_t)(summaries[a].minAmp*1000);p.amp1=(uint32_t)(summaries[b].minAmp*1000);p.seal();
  phase="FREQ_SAVING";if(!saveRec(freqPrefs,"pending",p))return fail("NVS");freqPending=p;
  if(rpc(wl::PrepareFreq,p.f0,p.f1,p.amp0,p.amp1)!=0||rpc(wl::CommitFreq)!=0||!commitRec(freqPrefs,freq,freqPending))return fail("COMMIT");
  if(rpc(wl::Finish,1)!=0)return fail("FINISH");
  logr("EVENT=SAVED_CANDIDATE;PROFILE=%08lX;F0=%lu;F1=%lu;AMP0=%lu;AMP1=%lu;CRC=%08lX;COMMAND_QUALIFIED=0",(unsigned long)p.id,(unsigned long)p.f0,(unsigned long)p.f1,(unsigned long)p.amp0,(unsigned long)p.amp1,(unsigned long)p.crc);
  return true;
}

// ---------- symbol-timing search (PZ015 procedure, radio control) ----------
tim::DurationStats stats[tim::DurationCount];
bool timingSearch(const wl::Options& o){
  session=esp_random()|1;sequence=0;phase="TIMING_START";stray=strayWeak=0;unsigned silentFalse=0,silentWeak=0;
  for(auto& s:stats)s=tim::DurationStats{};
  const uint32_t ov0=overruns,bad0=badChannel,clip0=clipped;const float r=rateEstimate();
  logr("EVENT=TIMING_START;SESSION=%08lX;PROFILE=%08lX;F0=%lu;F1=%lu;FRAMES=%lu;MASK=%lu;SILENT=%lu;RATE=%.1f;CONTROL=ESPNOW",
       (unsigned long)session,(unsigned long)freq.id,(unsigned long)freq.f0,(unsigned long)freq.f1,(unsigned long)o.frames,(unsigned long)o.mask,(unsigned long)o.silent,r);
  logf("THRESHOLDS;ENERGY_FACTOR=%.1f;SYMBOL_RATIO=%.1f;SCORE_MIN=%.2f;MARGIN_MIN=%.2f",tim::EnergyFactor,tim::SymbolRatio,tim::ScoreMin,tim::MarginMin);
  if(!freq.valid())return fail("NO_FREQUENCY_PROFILE");
  if(r<31000||r>32500)return fail("ADC_RATE");
  const int started=rpc(wl::Start,wl::KindTiming,freq.id,freq.f0,freq.f1);
  if(started!=0)return fail(started==3?"PEER_PROFILE_MISMATCH":"NO_PEER_ACK");
  if(rpc(wl::Tone,0)!=0||!pauseMs(300))return fail("LINK");
  phase="TIMING_BASELINE";engine.configure(r,freq.f0,freq.f1);engine.beginNoise();
  {Quiet q;if(!pauseMs(3000))return fail("CANCELLED");}
  const float noise=engine.endNoise();
  logr("BASELINE;SESSION=%08lX;NOISE=%.3f;OV=%lu;CLIP=%lu",(unsigned long)session,noise,(unsigned long)(overruns-ov0),(unsigned long)(clipped-clip0));
  if(noise<=0||overruns!=ov0||badChannel!=bad0||clipped!=clip0)return fail("BASELINE_HEALTH");
  engine.setNoise(noise);phase="TIMING_TRIALS";
  static uint8_t order[tim::DurationCount*50+50];unsigned n=0;
  for(unsigned i=0;i<tim::DurationCount;++i)if(o.mask>>i&1)for(unsigned k=0;k<o.frames;++k)order[n++]=uint8_t(i);
  for(unsigned k=0;k<o.silent;++k)order[n++]=tim::DurationCount;
  for(unsigned i=n-1;i>0;--i){const unsigned j=esp_random()%(i+1);const uint8_t t=order[j];order[j]=order[i];order[i]=t;}
  progressDone=0;progressTotal=n;
  for(unsigned trial=0;trial<n;++trial){
    const unsigned kind=order[trial];const bool isFrame=kind<tim::DurationCount;const unsigned T=isFrame?tim::Durations[kind]:0;
    heardCount=0;listening=true;const uint32_t t0=millis();
    if(isFrame&&rpc(wl::Frame,T,trial+1)!=0){listening=false;return fail("FRAME_REQUEST");}
    {Quiet q;if(!pauseMs(isFrame?300+1000+tim::FrameSymbols*T+300:2000)){listening=false;return fail("CANCELLED");}}
    listening=false;
    uint16_t payload=0;uint32_t delayMs=0,durationUs=0;
    if(isFrame){
      int res=-1;for(unsigned k=0;k<10&&(res=rpc(wl::Reveal,trial+1))==2;++k)if(!pauseMs(100))break;
      if(res!=0)return fail("REVEAL");
      payload=uint16_t(reply.b);delayMs=reply.c;durationUs=reply.d;
    }
    const int32_t expectedEnd=int32_t(delayMs+durationUs/1000);
    int matched=-1;unsigned extra=0,weakHere=0;
    for(unsigned k=0;k<heardCount;++k){
      const auto& h=heard[k];const int32_t err=int32_t(h.endMs-t0)-expectedEnd;
      const bool here=isFrame&&h.d.symbolMs==T&&abs(err)<=100;
      if(h.d.weak){if(here)++weakHere;else if(!isFrame)++silentWeak;continue;}
      if(here&&matched<0)matched=int(k);else ++extra;
    }
    if(isFrame){
      auto& s=stats[kind];++s.frames;s.extra+=extra;
      if(matched>=0){const auto& h=heard[matched];++s.detected;const unsigned errs=tim::popcount(uint32_t(h.d.payload^payload));
        s.bitErrors+=errs;if(!errs)++s.exact;
        s.minScore=fminf(s.minScore,h.d.score);s.minMargin=fminf(s.minMargin,h.d.minMargin);s.minEnergy=fminf(s.minEnergy,h.d.minEnergy);
        s.maxTimingMs=fmaxf(s.maxTimingMs,fabsf(float(int32_t(h.endMs-t0)-expectedEnd)));
      } else {++s.missed;if(weakHere)++s.weak;}
    } else silentFalse+=extra;
    const auto* h=matched>=0?&heard[matched]:nullptr;
    logf("TRIAL;SESSION=%08lX;INDEX=%u;KIND=%s;SYMBOL_MS=%u;DELAY_MS=%lu;DURATION_US=%lu;SENT=%04X;HEARD=%u;MATCH=%d;DECODED=%04X;BIT_ERRORS=%u;SCORE=%.3f;MARGIN=%.3f;ENERGY=%.1f;TIMING_MS=%ld;EXTRA=%u;WEAK=%u;OV=%lu;CLIP=%lu",
         (unsigned long)session,trial,isFrame?"FRAME":"SILENT",T,(unsigned long)delayMs,(unsigned long)durationUs,payload,heardCount,matched>=0,
         h?h->d.payload:0,h?tim::popcount(uint32_t(h->d.payload^payload)):0,h?h->d.score:0,h?h->d.minMargin:0,h?h->d.minEnergy:0,
         h?long(int32_t(h->endMs-t0)-expectedEnd):0L,extra,weakHere,(unsigned long)(overruns-ov0),(unsigned long)(clipped-clip0));
    ++progressDone;
    if(overruns!=ov0||badChannel!=bad0||engine.lostEvents())return fail("ADC_HEALTH");
    if(clipped!=clip0)return fail("CLIPPING");
  }
  for(unsigned i=0;i<tim::DurationCount;++i){if(!(o.mask>>i&1))continue;const auto& s=stats[i];
    logr("SUMMARY;SESSION=%08lX;SYMBOL_MS=%u;FRAMES=%u;DETECTED=%u;EXACT=%u;BIT_ERRORS=%u;MISSED=%u;EXTRA=%u;WEAK=%u;MIN_SCORE=%.3f;MIN_MARGIN=%.3f;MIN_ENERGY=%.1f;MAX_TIMING_MS=%.0f;PASS=%u",
         (unsigned long)session,tim::Durations[i],s.frames,s.detected,s.exact,s.bitErrors,s.missed,s.extra,s.weak,s.minScore,s.minMargin,s.minEnergy,s.maxTimingMs,s.passed());}
  logr("FALSE_DETECTIONS;SESSION=%08lX;SILENT_TRIALS=%lu;SILENT_FALSE=%u;SILENT_WEAK=%u;STRAY=%lu;STRAY_WEAK=%lu",
       (unsigned long)session,(unsigned long)o.silent,silentFalse,silentWeak,(unsigned long)stray,(unsigned long)strayWeak);
  if(silentFalse||stray)return fail("FALSE_DETECTIONS");
  const unsigned chosen=tim::choose(stats,o.mask);
  if(chosen>=tim::DurationCount)return fail("NO_PASSING_DURATION");
  const unsigned T=tim::Durations[chosen];
  tim::Timing q;q.id=session;q.profile=freq.id;q.f0=freq.f0;q.f1=freq.f1;q.symbolMs=T;q.seal();
  phase="TIMING_SAVING";if(!saveRec(timePrefs,"pending",q))return fail("NVS");timingPending=q;
  if(rpc(wl::PrepareTiming,T,freq.id)!=0||rpc(wl::CommitTiming)!=0||!commitRec(timePrefs,timing,timingPending))return fail("COMMIT");
  if(rpc(wl::Finish,1)!=0)return fail("FINISH");
  logr("EVENT=TIMING_SAVED;TIMING=%08lX;SYMBOL_MS=%u;PROFILE=%08lX;F0=%lu;F1=%lu;CRC=%08lX;COMMAND_QUALIFIED=0",
       (unsigned long)q.id,T,(unsigned long)q.profile,(unsigned long)q.f0,(unsigned long)q.f1,(unsigned long)q.crc);
  return true;
}

void runJob(){
  state=wl::CalRunning;beginRequested=false;cancelled=false;reason="NONE";lastResult=-1;
  eyePause=true;{const uint32_t t=millis();while(eyeBusy&&millis()-t<500)delay(1);}   // let a frame in progress finish
  const wl::Options o=options;
  logr("EVENT=JOB_START;KIND=%lu;FRAMES=%lu;MASK=%lu;SILENT=%lu",(unsigned long)o.kind,(unsigned long)o.frames,(unsigned long)o.mask,(unsigned long)o.silent);
  bool ok=true;const char* failedStage="NONE";
  if(o.kind&wl::KindFrequency){ok=frequencyCalibration();if(!ok){failedStage="FREQUENCY";rpc(wl::Finish,0);
    logr("EVENT=CAL_FAILED;SESSION=%08lX;PHASE=%s;REASON=%s;RPC=%d;OV=%lu;CLIP=%lu",(unsigned long)session,phase,reason,lastRpc,(unsigned long)overruns,(unsigned long)clipped);}}
  if(ok&&(o.kind&wl::KindTiming)){ok=timingSearch(o);listening=false;if(!ok){failedStage="TIMING";rpc(wl::Finish,0);
    logr("EVENT=TIMING_FAILED;SESSION=%08lX;PHASE=%s;REASON=%s;RPC=%d;OV=%lu;CLIP=%lu",(unsigned long)session,phase,reason,lastRpc,(unsigned long)overruns,(unsigned long)clipped);}}
  engine.setNoise(0);state=wl::CalIdle;idleSince=millis();lastResult=ok;phase=ok?"CAL_DONE":"CAL_FAILED";progressDone=progressTotal=0;
  idleLimit=ok&&timingUsable()?IdleAfterPass:IdleLong;
  logr("EVENT=SESSION_DONE;RESULT=%s;FAILED_STAGE=%s;REASON=%s;PROFILE=%08lX;TIMING=%08lX;SYMBOL_MS=%lu;NEXT=%s",ok?"PASS":"FAIL",failedStage,reason,
       (unsigned long)freq.id,(unsigned long)timing.id,(unsigned long)timing.symbolMs,idleLimit==IdleAfterPass?"LISTEN_IN_15_S":"CAL_IDLE");
  identity();
}

void setup(){
  pinMode(2,OUTPUT);pinMode(0,INPUT_PULLUP);pinMode(PinReed,INPUT_PULLUP);Serial.begin(115200);
  inbox=xQueueCreate(24,sizeof(Msg));
  if(!inbox||!freqPrefs.begin("pzcandidate",false)||!timePrefs.begin("pztiming",false)){Serial.println("FATAL=INIT");while(true)delay(1000);}
  readRec(freqPrefs,"active",freq);readRec(timePrefs,"active",timing);
  pinMode(PinLeakPower,OUTPUT);digitalWrite(PinLeakPower,LOW);pinMode(PinLeakSense,INPUT_PULLDOWN);
  WiFi.mode(WIFI_OFF);
  eyesReady=eyeGfx[0]->begin(DisplaySpiHz)&&eyeGfx[1]->begin(DisplaySpiHz);
  if(eyesReady){
    for(auto* g:eyeGfx)g->fillScreen(0);
    if(EyeBrows)eyes.look=eye::browLook();
    eyes.begin(millis(),esp_random());
    eyesForget();   // forces the first draw
    for(auto& a:eyeAsked)a.bright=-1;
    xTaskCreatePinnedToCore(eyeTask,"eyes",4096,nullptr,1,nullptr,0);
  }
  startAdc();
  delay(200);Serial.println("DESCRIPTION=" FIRMWARE_DESCRIPTION);
  enterListen();identity();
}
void loop(){
  service();
  if(state==wl::CalIdle&&beginRequested)runJob();
}
