#!/system/bin/sh
# PCM1 uses the TX digital microphones. The HAL owns the PCM2 speaker route.
exec /system/bin/tinymix -D 0 'MultiMedia2 Mixer TX_CODEC_DMA_TX_3' 1
