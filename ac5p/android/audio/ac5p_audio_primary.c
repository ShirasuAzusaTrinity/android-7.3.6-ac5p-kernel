#define LOG_TAG "audio_primary_ac5p"
#include <errno.h>
#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <log/log.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>

#define CARD 0
#define OUT_DEVICE 2
#define IN_DEVICE 1
#define RATE 48000
#define PERIOD 240
#define OUT_PERIOD 480
#define COUNT 4
#define SPEAKER_ROUTE "QUATERNARY_MI2S_RX Audio Mixer MultiMedia3"
struct adev {
    struct audio_hw_device hw;
    struct mixer *mixer;
    pthread_mutex_t lock;
    bool mic_muted;
    bool speaker_active;
    bool speaker_route_enabled_here;
};
struct out {
    struct audio_stream_out stream;
    struct adev *adev;
    struct pcm *pcm;
    pthread_mutex_t lock;
    bool standby;
};
struct in { struct audio_stream_in stream; struct adev *adev; struct pcm *pcm; pthread_mutex_t lock; bool standby; };
static int mixer_ready(struct adev*d){if(!d->mixer)d->mixer=mixer_open(CARD);return d->mixer?0:-ENODEV;}
static uint32_t outr(const struct audio_stream*s){(void)s;return RATE;}
static int setr(struct audio_stream*s,uint32_t r){(void)s;return r==RATE?0:-EINVAL;}
static audio_channel_mask_t outch(const struct audio_stream*s){(void)s;return AUDIO_CHANNEL_OUT_STEREO;}
static audio_format_t fmt(const struct audio_stream*s){(void)s;return AUDIO_FORMAT_PCM_16_BIT;}
static int setfmt(struct audio_stream*s,audio_format_t f){(void)s;return f==AUDIO_FORMAT_PCM_16_BIT?0:-EINVAL;}
static size_t outbuf(const struct audio_stream*s){return OUT_PERIOD*COUNT*audio_stream_out_frame_size((const struct audio_stream_out*)s);}
static size_t inbuf(const struct audio_stream*s){return PERIOD*COUNT*audio_stream_in_frame_size((const struct audio_stream_in*)s);}
static int noparam(struct audio_stream*s,const char*k){(void)s;(void)k;return 0;}
static char*getparam(const struct audio_stream*s,const char*k){(void)s;(void)k;return strdup("");}
static int dumpstream(const struct audio_stream*s,int fd){(void)s;(void)fd;return 0;}
static int effect(const struct audio_stream*s,effect_handle_t e){(void)s;(void)e;return 0;}
/* The first value of this mixer control enables the playback backend. */
static int enable_speaker_route(struct adev *dev)
{
    int result = mixer_ready(dev);
    if (result < 0)
        return result;

    struct mixer_ctl *control = mixer_get_ctl_by_name(dev->mixer, SPEAKER_ROUTE);
    if (!control)
        return -ENOENT;

    int enabled = mixer_ctl_get_value(control, 0);
    if (enabled < 0)
        return enabled;
    if (enabled)
        return 0;

    result = mixer_ctl_set_value(control, 0, 1);
    if (result == 0)
        dev->speaker_route_enabled_here = true;
    return result;
}

static void restore_speaker_route(struct adev *dev)
{
    if (!dev->speaker_route_enabled_here)
        return;

    struct mixer_ctl *control = mixer_get_ctl_by_name(dev->mixer, SPEAKER_ROUTE);
    if (mixer_ctl_set_value(control, 0, 0) == 0)
        dev->speaker_route_enabled_here = false;
    else
        ALOGE("Could not restore speaker route");
}

/* The caller holds the output stream lock. */
static void close_output_pcm(struct out *out)
{
    struct adev *dev = out->adev;
    pthread_mutex_lock(&dev->lock);
    if (out->pcm) {
        pcm_close(out->pcm);
        out->pcm = NULL;
        dev->speaker_active = false;
        restore_speaker_route(dev);
    }
    out->standby = true;
    pthread_mutex_unlock(&dev->lock);
}

static int standby_out(struct audio_stream *stream)
{
    struct out *out = (struct out *)stream;
    pthread_mutex_lock(&out->lock);
    close_output_pcm(out);
    pthread_mutex_unlock(&out->lock);
    return 0;
}

static int standby_in(struct audio_stream*s){struct in*i=(struct in*)s;pthread_mutex_lock(&i->lock);if(i->pcm){pcm_close(i->pcm);i->pcm=NULL;}i->standby=true;pthread_mutex_unlock(&i->lock);return 0;}
static uint32_t latency(const struct audio_stream_out*s){(void)s;return OUT_PERIOD*COUNT*1000/RATE;}
static int setvol(struct audio_stream_out *stream, float left, float right)
{
    /* The AudioFlinger mixer applies media volume to the PCM samples. */
    (void)stream;
    (void)left;
    (void)right;
    return -ENOSYS;
}

static ssize_t writeout(struct audio_stream_out *stream, const void *buffer, size_t bytes)
{
    struct out *out = (struct out *)stream;
    struct adev *dev = out->adev;
    ssize_t result = bytes;

    pthread_mutex_lock(&out->lock);
    if (!out->pcm) {
        pthread_mutex_lock(&dev->lock);
        if (dev->speaker_active) {
            result = -EBUSY;
        } else {
            result = enable_speaker_route(dev);
            if (result < 0)
                ALOGE("Speaker route: %s", strerror(-result));
        }
        if (result == 0) {
            struct pcm_config config = {
                .channels = 2,
                .rate = RATE,
                .period_size = OUT_PERIOD,
                .period_count = COUNT,
                .format = PCM_FORMAT_S16_LE,
                .start_threshold = OUT_PERIOD * COUNT / 2,
            };
            out->pcm = pcm_open(CARD, OUT_DEVICE, PCM_OUT | PCM_NORESTART, &config);
            if (out->pcm && pcm_is_ready(out->pcm)) {
                dev->speaker_active = true;
                out->standby = false;
            } else {
                ALOGE("PCM2 open: %s", out->pcm ? pcm_get_error(out->pcm) : "null");
                if (out->pcm)
                    pcm_close(out->pcm);
                out->pcm = NULL;
                restore_speaker_route(dev);
                result = -ENODEV;
            }
        }
        pthread_mutex_unlock(&dev->lock);
    }
    if (out->pcm) {
        if (pcm_write(out->pcm, buffer, bytes) == 0) {
            result = bytes;
        } else {
            ALOGE("PCM2 write: %s", pcm_get_error(out->pcm));
            close_output_pcm(out);
            result = -EIO;
        }
    }
    pthread_mutex_unlock(&out->lock);
    if (result < 0) {
        /* Pace failed writes while the next call attempts to reopen PCM2. */
        uint64_t ns = (uint64_t)bytes * 1000000000 / (RATE * 2 * sizeof(int16_t));
        struct timespec delay = { .tv_sec = ns / 1000000000, .tv_nsec = ns % 1000000000 };
        nanosleep(&delay, NULL);
    }
    return result;
}
static int render(const struct audio_stream_out*s,uint32_t*f){(void)s;*f=0;return -EINVAL;}
static int timestamp(const struct audio_stream_out*s,int64_t*t){(void)s;*t=0;return -EINVAL;}
static uint32_t inr(const struct audio_stream*s){(void)s;return RATE;}
static audio_channel_mask_t inch(const struct audio_stream *stream)
{
    (void)stream;
    return AUDIO_CHANNEL_IN_STEREO;
}

static int in_set_gain(struct audio_stream_in*s,float g){(void)s;(void)g;return 0;}
static ssize_t readin(struct audio_stream_in*s,void*b,size_t n){struct in*i=(struct in*)s;pthread_mutex_lock(&i->lock);if(!i->pcm){struct pcm_config c={.channels=2,.rate=RATE,.period_size=PERIOD,.period_count=COUNT,.format=PCM_FORMAT_S16_LE,.start_threshold=0,.stop_threshold=UINT_MAX,.silence_threshold=0};i->pcm=pcm_open(CARD,IN_DEVICE,PCM_IN,&c);if(!i->pcm||!pcm_is_ready(i->pcm)){ALOGE("PCM1 capture open: %s",i->pcm?pcm_get_error(i->pcm):"null");if(i->pcm)pcm_close(i->pcm);i->pcm=NULL;pthread_mutex_unlock(&i->lock);memset(b,0,n);return n;}i->standby=false;}if(pcm_read(i->pcm,b,n)<0){ALOGE("PCM1 capture read: %s",pcm_get_error(i->pcm));pthread_mutex_unlock(&i->lock);memset(b,0,n);return n;}pthread_mutex_unlock(&i->lock);pthread_mutex_lock(&i->adev->lock);bool m=i->adev->mic_muted;pthread_mutex_unlock(&i->adev->lock);if(m)memset(b,0,n);return n;}
static uint32_t lost(struct audio_stream_in*s){(void)s;return 0;}
static int position(const struct audio_stream_in*s,int64_t*f,int64_t*t){(void)s;*f=0;*t=0;return 0;}
static int openout(struct audio_hw_device*h,audio_io_handle_t x,audio_devices_t d,audio_output_flags_t fl,struct audio_config*c,struct audio_stream_out**r,const char*a){(void)x;(void)d;(void)fl;(void)a;if((c->sample_rate&&c->sample_rate!=RATE)||(c->format!=AUDIO_FORMAT_DEFAULT&&c->format!=AUDIO_FORMAT_PCM_16_BIT)||(c->channel_mask!=AUDIO_CHANNEL_NONE&&c->channel_mask!=AUDIO_CHANNEL_OUT_STEREO))return -EINVAL;c->sample_rate=RATE;c->format=AUDIO_FORMAT_PCM_16_BIT;c->channel_mask=AUDIO_CHANNEL_OUT_STEREO;struct out*o=calloc(1,sizeof(*o));if(!o)return -ENOMEM;o->adev=(struct adev*)h;o->standby=true;pthread_mutex_init(&o->lock,NULL);o->stream.common.get_sample_rate=outr;o->stream.common.set_sample_rate=setr;o->stream.common.get_buffer_size=outbuf;o->stream.common.get_channels=outch;o->stream.common.get_format=fmt;o->stream.common.set_format=setfmt;o->stream.common.standby=standby_out;o->stream.common.dump=dumpstream;o->stream.common.set_parameters=noparam;o->stream.common.get_parameters=getparam;o->stream.common.add_audio_effect=effect;o->stream.common.remove_audio_effect=effect;o->stream.get_latency=latency;o->stream.set_volume=setvol;o->stream.write=writeout;o->stream.get_render_position=render;o->stream.get_next_write_timestamp=timestamp;*r=&o->stream;return 0;}
static void closeout(struct audio_hw_device*h,struct audio_stream_out*s){(void)h;standby_out(&s->common);pthread_mutex_destroy(&((struct out*)s)->lock);free(s);}
static size_t in_size(const struct audio_hw_device*h,const struct audio_config*c){(void)h;size_t ch=audio_channel_count_from_in_mask(c->channel_mask?c->channel_mask:AUDIO_CHANNEL_IN_STEREO);return PERIOD*COUNT*(c->format==AUDIO_FORMAT_PCM_8_BIT?1:2)*ch;}
static int openin(struct audio_hw_device*h,audio_io_handle_t x,audio_devices_t d,struct audio_config*c,struct audio_stream_in**r,audio_input_flags_t fl,const char*a,audio_source_t so){(void)x;(void)d;(void)fl;(void)a;(void)so;if((c->sample_rate&&c->sample_rate!=RATE)||(c->format!=AUDIO_FORMAT_DEFAULT&&c->format!=AUDIO_FORMAT_PCM_16_BIT)||(c->channel_mask!=AUDIO_CHANNEL_NONE&&c->channel_mask!=AUDIO_CHANNEL_IN_STEREO))return -EINVAL;c->sample_rate=RATE;c->format=AUDIO_FORMAT_PCM_16_BIT;c->channel_mask=AUDIO_CHANNEL_IN_STEREO;struct in*i=calloc(1,sizeof(*i));if(!i)return -ENOMEM;i->adev=(struct adev*)h;i->standby=true;pthread_mutex_init(&i->lock,NULL);i->stream.common.get_sample_rate=inr;i->stream.common.set_sample_rate=setr;i->stream.common.get_buffer_size=inbuf;i->stream.common.get_channels=inch;i->stream.common.get_format=fmt;i->stream.common.set_format=setfmt;i->stream.common.standby=standby_in;i->stream.common.dump=dumpstream;i->stream.common.set_parameters=noparam;i->stream.common.get_parameters=getparam;i->stream.common.add_audio_effect=effect;i->stream.common.remove_audio_effect=effect;i->stream.set_gain=in_set_gain;i->stream.read=readin;i->stream.get_input_frames_lost=lost;i->stream.get_capture_position=position;*r=&i->stream;return 0;}
static void closein(struct audio_hw_device*h,struct audio_stream_in*s){(void)h;standby_in(&s->common);pthread_mutex_destroy(&((struct in*)s)->lock);free(s);}
static int initcheck(const struct audio_hw_device*h){(void)h;return 0;}
static int setmode(struct audio_hw_device*h,audio_mode_t m){(void)h;(void)m;return 0;}
static int setvoice(struct audio_hw_device*h,float v){(void)h;(void)v;return -ENOSYS;}
static int setmute(struct audio_hw_device*h,bool m){struct adev*d=(struct adev*)h;pthread_mutex_lock(&d->lock);d->mic_muted=m;pthread_mutex_unlock(&d->lock);return 0;}
static int getmute(const struct audio_hw_device*h,bool*m){struct adev*d=(struct adev*)h;pthread_mutex_lock(&d->lock);*m=d->mic_muted;pthread_mutex_unlock(&d->lock);return 0;}
static int setparam(struct audio_hw_device*h,const char*k){(void)h;(void)k;return 0;}
static char*getdevparams(const struct audio_hw_device*h,const char*k){(void)h;(void)k;return strdup("");}
/* The board exposes one fixed playback path and one fixed capture path. */
enum { SPEAKER_PATCH = 1, MIC_PATCH = 2 };

static int create_patch(struct audio_hw_device *hw,
                        unsigned int num_sources, const struct audio_port_config *sources,
                        unsigned int num_sinks, const struct audio_port_config *sinks,
                        audio_patch_handle_t *handle)
{
    (void)hw;
    if (!handle || !sources || !sinks || num_sources != 1 || num_sinks != 1)
        return -EINVAL;

    audio_patch_handle_t route;
    if (sources[0].type == AUDIO_PORT_TYPE_MIX && sinks[0].type == AUDIO_PORT_TYPE_DEVICE &&
        sinks[0].ext.device.type == AUDIO_DEVICE_OUT_SPEAKER) {
        route = SPEAKER_PATCH;
    } else if (sources[0].type == AUDIO_PORT_TYPE_DEVICE && sinks[0].type == AUDIO_PORT_TYPE_MIX &&
               sources[0].ext.device.type == AUDIO_DEVICE_IN_BUILTIN_MIC) {
        route = MIC_PATCH;
    } else {
        return -EINVAL;
    }

    if (*handle != AUDIO_PATCH_HANDLE_NONE && *handle != route)
        return -EINVAL;
    *handle = route;
    return 0;
}

static int release_patch(struct audio_hw_device *hw, audio_patch_handle_t handle)
{
    (void)hw;
    return handle == SPEAKER_PATCH || handle == MIC_PATCH ? 0 : -EINVAL;
}

static int dumpdev(const audio_hw_device_t*h,int fd){(void)h;(void)fd;return 0;}
static int closehw(hw_device_t*w){struct adev*d=(struct adev*)w;if(d->mixer)mixer_close(d->mixer);pthread_mutex_destroy(&d->lock);free(d);return 0;}
static int openhw(const hw_module_t*m,const char*n,hw_device_t**r){if(strcmp(n,AUDIO_HARDWARE_INTERFACE))return -EINVAL;struct adev*d=calloc(1,sizeof(*d));if(!d)return -ENOMEM;d->hw.common.tag=HARDWARE_DEVICE_TAG;d->hw.common.version=AUDIO_DEVICE_API_VERSION_3_0;d->hw.common.module=(struct hw_module_t*)m;d->hw.common.close=closehw;d->hw.init_check=initcheck;d->hw.set_voice_volume=setvoice;d->hw.set_mode=setmode;d->hw.set_mic_mute=setmute;d->hw.get_mic_mute=getmute;d->hw.set_parameters=setparam;d->hw.get_parameters=getdevparams;d->hw.get_input_buffer_size=in_size;d->hw.open_output_stream=openout;d->hw.close_output_stream=closeout;d->hw.open_input_stream=openin;d->hw.close_input_stream=closein;d->hw.dump=dumpdev;d->hw.create_audio_patch=create_patch;d->hw.release_audio_patch=release_patch;pthread_mutex_init(&d->lock,NULL);*r=&d->hw.common;return 0;}
static struct hw_module_methods_t methods={.open=openhw};
struct audio_module HAL_MODULE_INFO_SYM={.common={.tag=HARDWARE_MODULE_TAG,.module_api_version=AUDIO_MODULE_API_VERSION_0_1,.hal_api_version=HARDWARE_HAL_API_VERSION,.id=AUDIO_HARDWARE_MODULE_ID,.name="AC5P Primary Audio HAL",.author="AC5P",.methods=&methods}};
