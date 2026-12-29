obj-m := tb375fc-camera.o

targets += capture.dtbo capture-data.h

quiet_cmd_capture_dtbo = DTC     $@
      cmd_capture_dtbo = dtc -@ -I dts -O dtb -o $@ $<

quiet_cmd_capture_header = GEN     $@
      cmd_capture_header = xxd -i -n capture_dtbo $< > $@

$(obj)/capture.dtbo: $(src)/camera.dts FORCE
	$(call if_changed,capture_dtbo)

$(obj)/capture-data.h: $(obj)/capture.dtbo FORCE
	$(call if_changed,capture_header)

$(obj)/tb375fc-camera.o: $(obj)/capture-data.h
