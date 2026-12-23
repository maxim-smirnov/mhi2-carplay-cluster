# Opens the hotspot for CarPlay: the unit's own rules let the phone reach nothing but its DHCP,
# DNS and UPnP services there. Same ports the unit opens for CarPlay over the cable, plus mDNS and
# 6003, the second choice for asking for lost music packets again.
# Every added line ends in the mark carplay-tt, which removes it again.
/carplay-tt$/d
/^block in quick on \$wlan_if from any to (\$wlan_if)/i\
pass in quick on $wlan_if inet proto udp from any to 224.0.0.251 port 5353 allow-opts queue(control_out, control_ack) # carplay-tt\
pass in quick on $wlan_if inet6 proto udp from any to FF02::FB port 5353 allow-opts queue(control_out, control_ack) # carplay-tt\
pass in quick on $wlan_if proto tcp from any to ($wlan_if) port { 5000:5001, 5010, 6000:6001, 6200 } keep state allow-opts queue(control_out, control_ack) # carplay-tt\
pass in quick on $wlan_if proto tcp from any to ($wlan_if) port { 6030, 6100, 7000:7001, 7100 } keep state allow-opts queue(video_out, video_ack) # carplay-tt\
pass in quick on $wlan_if proto udp from any to ($wlan_if) port { 5001, 5353, 6000:6003, 6010:6011, 6020:6021, 7010:7011, 7070:7071 } keep state allow-opts queue(audio_out, audio_ack) # carplay-tt
