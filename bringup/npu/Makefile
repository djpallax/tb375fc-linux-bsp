obj-m := tb375fc-apu.o

targets += apu.dtbo apu-dtbo.h

quiet_cmd_apu_dtbo = DTC     $@
      cmd_apu_dtbo = dtc -@ -I dts -O dtb -o $@ $<

quiet_cmd_apu_header = GEN     $@
      cmd_apu_header = xxd -i -n apu_dtbo $< > $@

$(obj)/apu.dtbo: $(src)/apu.dts FORCE
	$(call if_changed,apu_dtbo)

$(obj)/apu-dtbo.h: $(obj)/apu.dtbo FORCE
	$(call if_changed,apu_header)

$(obj)/tb375fc-apu.o: $(obj)/apu-dtbo.h
