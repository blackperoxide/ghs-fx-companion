#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>
using namespace juce;
struct Head : AudioPlayHead { double ppq=0,bpm=90; bool on=true; Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setPpqPosition(ppq); p.setBpm(bpm); p.setIsPlaying(on); return p; } };
static int bad=0; static void check(bool ok,String s){ std::cout<<(ok?"ok    ":"FAIL  ")<<s<<std::endl; if(!ok)++bad; }
static void pump(int ms){ MessageManager::getInstance()->runDispatchLoopUntil(ms); }
// Swap the plugin's own state inside JUCE's VST3 wrapper blob
static ValueTree inner(AudioPluginInstance& p, MemoryBlock* rawOut=nullptr){ MemoryBlock m; p.getStateInformation(m); auto x=AudioProcessor::getXmlFromBinary(m.getData(),(int)m.getSize()); if(!x) return {}; MemoryBlock c; auto* e=x->getChildByName("IComponent"); if(!e) return {}; c.fromBase64Encoding(e->getAllSubText()); if(rawOut)*rawOut=c; return ValueTree::readFromData(c.getData(),c.getSize()); }
static void setInner(AudioPluginInstance& p,const ValueTree& t){ MemoryBlock m; p.getStateInformation(m); auto x=AudioProcessor::getXmlFromBinary(m.getData(),(int)m.getSize()); MemoryBlock c; { MemoryOutputStream o(c,false); t.writeToStream(o);} for(auto* tag:{"IComponent"}) if(auto* e=x->getChildByName(tag)){ e->deleteAllChildElements(); e->addTextElement(c.toBase64Encoding()); } MemoryBlock out; AudioProcessor::copyXmlToBinary(*x,out); p.setStateInformation(out.getData(),(int)out.getSize()); }
int main(int argc,char** argv){
  ScopedJuceInitialiser_GUI gui; const double sr=48000; const int bs=256; Head head;
  File wav=File::createTempFile("wav"); { AudioBuffer<float> b(2,(int)(32*0.8*sr)); b.clear(); for(int k=0;k<32;++k)for(int c=0;c<2;++c)for(int i=40;i<90;++i)b.setSample(c,(int)(k*0.8*sr)+i,0.8f); WavAudioFormat f; std::unique_ptr<AudioFormatWriter> w(f.createWriterFor(new FileOutputStream(wav),sr,2,24,{},0)); w->writeFromAudioSampleBuffer(b,0,b.getNumSamples()); }
  VST3PluginFormat fmt; OwnedArray<PluginDescription> d; fmt.findAllTypesForFile(d,argv[1]); check(d.size()>0,"plugin found"); if(!d.size())return 1;
  auto make=[&]{ String err; auto p=fmt.createInstanceFromDescription(*d[0],sr,bs,err); if(!p) std::cout<<err<<std::endl; p->setPlayHead(&head); p->enableAllBuses(); p->setPlayConfigDetails(2,2,sr,bs); p->prepareToPlay(sr,bs); return p; };
  auto p=make(); pump(300);
  auto t=inner(*p); check(t.isValid()&&t.getChildWithName("FlipState").isValid(),"a Logic-style save now contains the Flip"); if(!t.isValid())return 1;
  auto f=t.getChildWithName("FlipState"); f.setProperty("file",wav.getFullPathName(),nullptr); f.setProperty("bpm",75.0,nullptr); f.setProperty("firstBeat",0.0,nullptr); f.setProperty("sliceKeys",true,nullptr); f.setProperty("sliceMap",1,nullptr);
  auto run=[&](AudioPluginInstance& q,double startPpq,int blocks,std::vector<int> notes={}){ AudioBuffer<float> all(2,blocks*bs); for(int b=0;b<blocks;++b){ AudioBuffer<float> a(jmax(2,q.getTotalNumInputChannels(),q.getTotalNumOutputChannels()),bs); a.clear(); MidiBuffer m; for(int n:notes) if(n==b*bs) m.addEvent(MidiMessage::noteOn(1,60,(uint8)110),0); head.ppq=startPpq+b*bs/sr*head.bpm/60; q.processBlock(a,m); for(int c=0;c<2;++c)all.copyFrom(c,b*bs,a,c,0,bs);} return all; };
  if (argc > 2) // your own file instead, e.g. one that is only in iCloud
  {
    f.setProperty("file", String(argv[2]), nullptr); f.removeProperty("bpm", nullptr); run(*p,0,4); setInner(*p,t);
    float peak=0; int waited=0; for(; waited<120000 && peak<0.01f; waited+=1000){ pump(1000); peak=run(*p,0,40,{0}).getMagnitude(0,40*bs); }
    check(peak>=0.01f,"plays a slice of "+File(argv[2]).getFileName()+" after "+String(waited/1000)+" s"); p.reset(); wav.deleteFile(); return bad;
  }
  run(*p,0,4); setInner(*p,t); pump(4000);
  auto quiet=run(*p,0,40); check(quiet.getMagnitude(0,quiet.getNumSamples())<1e-4f,"silent until a slice is played");
  auto a=run(*p,0,40,{10*bs}); check(a.getMagnitude(0,10*bs)<1e-4f&&a.getMagnitude(10*bs,30*bs)>0.05f,"MIDI note plays a slice out of the real plugin ("+String(a.getMagnitude(10*bs,30*bs),2)+")");
  int first=-1; for(int i=0;i<a.getNumSamples()&&first<0;++i) if(std::abs(a.getSample(0,i))>0.02f) first=i; check(std::abs(first-(10*bs+40))<150,"on time ("+String((first-10*bs-40)/sr*1000,2)+" ms)");
  auto s=inner(*p); auto fs=s.getChildWithName("FlipState"); check(fs.getProperty("file").toString()==wav.getFullPathName()&&(int)fs.getProperty("sliceMap")==1,"settings saved back");
  auto q=make(); setInner(*q,s); pump(4000); auto a2=run(*q,0,40,{10*bs}); check(a2.getMagnitude(0,a2.getNumSamples())>0.05f,"a reopened song plays its slices again");
  p.reset(); q.reset(); wav.deleteFile(); std::cout<<(bad?"FAILED":"all passed")<<std::endl; return bad; }
