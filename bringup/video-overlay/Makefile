obj-m := tb375fc-video-overlay.o

targets += video.dtbo video-data.h

quiet_cmd_video_dtbo = DTC     $@
      cmd_video_dtbo = dtc -@ -I dts -O dtb -o $@ $<

quiet_cmd_video_header = GEN     $@
      cmd_video_header = xxd -i -n video_dtbo $< > $@

$(obj)/video.dtbo: $(src)/video.dts FORCE
	$(call if_changed,video_dtbo)

$(obj)/video-data.h: $(obj)/video.dtbo FORCE
	$(call if_changed,video_header)

$(obj)/tb375fc-video-overlay.o: $(obj)/video-data.h
