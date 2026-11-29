#include "x4_audio.h"
#include "x4_music.h"
#include "x4_sfx.h"
#include "x4_n05_platform.h"
#include <string.h>
static X4Music music;static char root[1024];static unsigned errors;static int track=-1;
void x4_audio_close(void){x4_music_close(&music);x4_sfx_close();track=-1;}
void x4_audio_init(const char* music_root,const char* sfx_root){
 x4_audio_close();errors=0;root[0]=0;if(music_root&&strlen(music_root)<sizeof root)strcpy(root,music_root);x4_sfx_config(sfx_root);
}
unsigned x4_audio_errors(void){return errors+x4_sfx_errors();}
int x4_audio_track(void){return track;}
void x4_audio_update(void){
 int selection;unsigned gain;
 if(x4_n05_music_request(&selection,&gain)){
  if(selection<0){x4_music_close(&music);track=-1;x4_n05_music_status(0);}
  else if(x4_music_open(&music,root,selection,gain)){++errors;x4_music_close(&music);track=-1;x4_n05_music_status(0);}
  else{track=selection;x4_n05_music_status(1);}
 }
 music.gain=x4_n05_music_gain();
}
static void music_finish_read(void){
 if(music.file&&(music.finished||music.error)){
  errors+=!!music.error;x4_music_close(&music);track=-1;x4_n05_music_status(0);
 }
}

void x4_audio_read(int16_t* output,size_t frames){
 x4_music_read(&music,output,frames);x4_sfx_mix(output,frames);music_finish_read();
}
void x4_audio_read_stereo(int16_t* output,size_t frames){
 x4_music_read(&music,output,frames);
 /* The old mono channel used pan 64. The stereo channels are hard-panned,
  * so split centered music at half gain and expand backwards in place. */
 for(size_t i=frames;i>0;--i){
  int16_t sample=(int16_t)(output[i-1]/2);
  output[2*i-2]=output[2*i-1]=sample;
 }
 x4_sfx_mix_stereo(output,frames);music_finish_read();
}

void x4_audio_read_muted_stereo(int16_t* output,size_t frames){
 x4_music_read(&music,output,frames);
 x4_sfx_advance_stereo(frames);
 music_finish_read();
 memset(output,0,frames*2*sizeof *output);
}
