#!/system/bin/sh
# AC5P audio bring-up.
#
# 1) The GSI ships the Google/goldfish audio HAL as the IDevicesFactory
#    implementation (android.hardware.audio@7.0-impl.ranchu.so). Its
#    talsa::pcmOpen(dev, card, ...) ends up calling pcm_open(card, device, ...)
#    with the first two arguments swapped, so it always asks for
#    card 0 / device 0.  This board exposes only pcmC0D2p for playback, so the
#    HAL fell back to its NullSink and AudioFlinger played into silence.
#    Creating pcmC0D0p with the same device number as pcmC0D2p fixes it.
if [ ! -e /dev/snd/pcmC0D0p ]; then
    ln -s /dev/snd/pcmC0D2p /dev/snd/pcmC0D0p 2>/dev/null \
        || mknod /dev/snd/pcmC0D0p c 116 4 2>/dev/null
    chown system:audio /dev/snd/pcmC0D0p 2>/dev/null
    chmod 0660 /dev/snd/pcmC0D0p 2>/dev/null
fi

# Ranchu also opens card 0/device 0 for capture. The AC5P TX microphone
# works on device 1. Keep the unmodified VA node under a separate name.
capture=/dev/snd/pcmC0D0c
tx_capture=/dev/snd/pcmC0D1c
va_capture=/dev/snd/pcmC0D0c-va
if [ -c "$tx_capture" ] && [ -c "$capture" ] && [ ! -L "$capture" ] && [ ! -e "$va_capture" ]; then
    if mv "$capture" "$va_capture"; then
        ln -s "$tx_capture" "$capture" || mv "$va_capture" "$capture"
    fi
fi

# 2) Arm the AudioReach backend + SmartPA so the MI2S bit clock is running
#    before any stream is opened.
tinymix -D 0 'QUATERNARY_MI2S_RX Audio Mixer MultiMedia3' 1 2>/dev/null
tinymix -D 0 'MultiMedia2 Mixer TX_CODEC_DMA_TX_3' 1 2>/dev/null
tinymix -D 0 aw8896_speaker_switch On 2>/dev/null
tinymix -D 0 aw8896_rx_volume 8 2>/dev/null

# 3) Restart the HAL so it picks up the alias instead of its cached NullSink.
setprop ctl.restart vendor.audio-hal 2>/dev/null
