#pragma once
#include "gcs.h"
#include "telemetry/Blackbox.h"
// Decode the separate PIO TX output as interleaved MAVLink 2 / Blackbox records.
namespace port {
inline uint8_t bytes[320]{};
inline unsigned n=0, length=0, bad=0, records=0, mav=0, lost=0;
inline uint32_t next=0, gaps=0, att=0, rcCount=0, sys=0;
inline uint8_t expectedSeq=0;
inline SimStreamStats logFlight, logHealth,heartbeat;
inline mavlink_status_t state{};
inline mavlink_message_t partial{},decoded{};
inline void receive(uint8_t c){
    if(n==0&&c!=0x42&&c!=MAVLINK_STX){++bad;return;}
    assert(n<sizeof bytes);
    bytes[n++]=c;
    if(bytes[0]==0x42){
        if(n==6){
            length=sizeof(BlackboxRecordHeader)+bytes[4]+(unsigned(bytes[5])<<8)+2;
            assert(bytes[1]==0x42&&length<=sizeof bytes);
        }
        if(length&&n==length){
            BlackboxRecordHeader h{};
            memcpy(&h,bytes,sizeof h);
            if(Blackbox::crc16(bytes,n-2)!=(bytes[n-2]|(bytes[n-1]<<8)))++bad;
            if(h.sequence!=next)lost+=h.sequence-next;
            next=h.sequence+1;
            if(h.type==1)logFlight.record(millis());
            if(h.type==3)logHealth.record(millis());
            ++records;
            n=length=0;
        }
    } else {
        auto rc=mavlink_frame_char_buffer(&partial,&state,c,&decoded,nullptr);
        if(rc==MAVLINK_FRAMING_OK){
            if(mav && expectedSeq!=decoded.seq) ++gaps;
            expectedSeq=uint8_t(decoded.seq+1);
            if(decoded.msgid==MAVLINK_MSG_ID_ATTITUDE)++att;
            if(decoded.msgid==MAVLINK_MSG_ID_RC_CHANNELS)++rcCount;
            if(decoded.msgid==MAVLINK_MSG_ID_SYS_STATUS)++sys;
            ++mav;
            if(decoded.msgid==MAVLINK_MSG_ID_HEARTBEAT)heartbeat.record(millis());
            n=0;
        }else if(rc!=MAVLINK_FRAMING_INCOMPLETE){++bad;n=0;}
    }
}
}
