#!/system/bin/sh
# AC5P audio bring-up.
#
# Ranchu opens playback on card 0/device 0. The AC5P speaker is on
# card 0/device 2, so expose it under the name expected by Ranchu.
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

# Arm the AudioReach backend + SmartPA so the MI2S bit clock is running
#    before any stream is opened.
tinymix -D 0 'QUATERNARY_MI2S_RX Audio Mixer MultiMedia3' 1 2>/dev/null
tinymix -D 0 'MultiMedia2 Mixer TX_CODEC_DMA_TX_3' 1 2>/dev/null
tinymix -D 0 aw8896_speaker_switch On 2>/dev/null
tinymix -D 0 aw8896_rx_volume 8 2>/dev/null

# Restart the HAL so it picks up the alias instead of its cached NullSink.
setprop ctl.restart vendor.audio-hal 2>/dev/null
