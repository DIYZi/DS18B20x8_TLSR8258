#ifndef SRC_INCLUDE_APP_ON_OFF_H_
#define SRC_INCLUDE_APP_ON_OFF_H_

void cmdOnOff(uint8_t endpoint);

/* On/Off cluster of the temperature endpoints: ON = link sensor to slot */
status_t appOnOffCb(zclIncomingAddrInfo_t *pAddrInfo, uint8_t cmdId, void *cmdPayload);

#endif /* SRC_INCLUDE_APP_ON_OFF_H_ */
