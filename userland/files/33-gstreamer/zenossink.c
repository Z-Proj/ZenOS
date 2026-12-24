#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <gst/gst.h>
#include <gst/audio/gstaudiosink.h>

#define PACKAGE "zenos"
#define DEV "/dev/dsp"
#define IOC_GET_RATE 0x4102
#define MIX_BYTES 32768

typedef struct
{
    GstAudioSink parent;
    int fd;
} ZenosSink;

typedef struct
{
    GstAudioSinkClass parent;
} ZenosSinkClass;

G_DEFINE_TYPE(ZenosSink, zenos_sink, GST_TYPE_AUDIO_SINK)

static GstStaticPadTemplate tmpl = GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("audio/x-raw,format=S16LE,layout=interleaved,channels=2,rate=[8000,96000]"));

static uint32_t device_rate(void)
{
    uint32_t rate = 0;
    int fd = open(DEV, O_WRONLY);
    if (fd >= 0)
    {
        if (ioctl(fd, IOC_GET_RATE, &rate) < 0)
            rate = 0;
        close(fd);
    }
    return rate ? rate : 48000;
}

static GstCaps *get_caps(GstBaseSink *sink, GstCaps *filter)
{
    GstCaps *caps = gst_caps_new_simple("audio/x-raw",
        "format", G_TYPE_STRING, "S16LE", "layout", G_TYPE_STRING, "interleaved",
        "channels", G_TYPE_INT, 2, "rate", G_TYPE_INT, (int)device_rate(), NULL);
    if (filter)
    {
        GstCaps *out = gst_caps_intersect_full(filter, caps, GST_CAPS_INTERSECT_FIRST);
        gst_caps_unref(caps);
        return out;
    }
    return caps;
}

static gboolean sink_open(GstAudioSink *s)
{
    ZenosSink *z = (ZenosSink *)s;
    z->fd = open(DEV, O_WRONLY);
    return z->fd >= 0;
}

static gboolean sink_close(GstAudioSink *s)
{
    ZenosSink *z = (ZenosSink *)s;
    if (z->fd >= 0)
        close(z->fd);
    z->fd = -1;
    return TRUE;
}

static gboolean sink_prepare(GstAudioSink *s, GstAudioRingBufferSpec *spec)
{
    return TRUE;
}

static gboolean sink_unprepare(GstAudioSink *s)
{
    return TRUE;
}

static gint sink_write(GstAudioSink *s, gpointer data, guint length)
{
    ZenosSink *z = (ZenosSink *)s;
    return write(z->fd, data, length) < 0 ? -1 : (gint)length;
}

static guint sink_delay(GstAudioSink *s)
{
    return MIX_BYTES / 4;
}

static void sink_reset(GstAudioSink *s)
{
}

static void zenos_sink_class_init(ZenosSinkClass *klass)
{
    GstElementClass *element = GST_ELEMENT_CLASS(klass);
    GstAudioSinkClass *audio = GST_AUDIO_SINK_CLASS(klass);
    gst_element_class_add_static_pad_template(element, &tmpl);
    gst_element_class_set_static_metadata(element, "ZenOS audio sink", "Sink/Audio",
        "Plays to /dev/dsp", "ZenOS");
    GST_BASE_SINK_CLASS(klass)->get_caps = get_caps;
    audio->open = sink_open;
    audio->close = sink_close;
    audio->prepare = sink_prepare;
    audio->unprepare = sink_unprepare;
    audio->write = sink_write;
    audio->delay = sink_delay;
    audio->reset = sink_reset;
}

static void zenos_sink_init(ZenosSink *z)
{
    z->fd = -1;
}

static gboolean plugin_init(GstPlugin *plugin)
{
    return gst_element_register(plugin, "zenossink", GST_RANK_PRIMARY + 100, zenos_sink_get_type());
}

GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, zenos, "ZenOS audio output",
    plugin_init, "1.0", "LGPL", "zenos", "https://github.com/Z-Proj/ZenOS")
