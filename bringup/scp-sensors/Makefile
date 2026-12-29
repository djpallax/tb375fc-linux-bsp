obj-m := mt6897-scp-sensors.o tb375fc-scp-overlay.o

targets += scp.dtbo scp-data.h

quiet_cmd_scp_dtbo = DTC     $@
      cmd_scp_dtbo = dtc -@ -I dts -O dtb -o $@ $<

quiet_cmd_scp_header = GEN     $@
      cmd_scp_header = xxd -i -n scp_dtbo $< > $@

$(obj)/scp.dtbo: $(src)/scp.dts FORCE
	$(call if_changed,scp_dtbo)

$(obj)/scp-data.h: $(obj)/scp.dtbo FORCE
	$(call if_changed,scp_header)

$(obj)/tb375fc-scp-overlay.o: $(obj)/scp-data.h
