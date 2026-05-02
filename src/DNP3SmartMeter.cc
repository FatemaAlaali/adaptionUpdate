#include <omnetpp.h>
#include "DNP3SmartMeter.h"
#include <cstring>

using namespace omnetpp;

Define_Module(DNP3SmartMeter);
void DNP3SmartMeter::initialize()
{
    ackTimer = new cMessage("ackTimeout");
    eventTimer = new cMessage("eventTimer");

    seq = 0;
    currentSeq = -1;
    waitingForAck = false;
    packetsSent = 0;
    currentPacketGenTime = -1;

    totalPackets = par("totalPackets");
    ackTimeout = par("ackTimeout");
    eventBytes = par("eventBytes");
    stopGenerationTime = par("stopGenerationTime");

    scheduleAt(simTime() + par("eventInterval").doubleValue(), eventTimer);

    //initializing the adaption meter
    aggregationWindow = par("aggregationWindow").doubleValue();
    maxEventsPerReport = par("maxEventsPerReport").intValue();
    ackTimeout = par("ackTimeout").doubleValue();

    bufferedEvents = 0;

    aggregationTimer = new cMessage("aggregationTimer");
    scheduleAt(simTime() + aggregationWindow, aggregationTimer);
}

void DNP3SmartMeter::sendEventReport(bool isRetransmission)
{
    if (isRetransmission)
        retransmissionCount++;

    if (!isRetransmission)
        generatedEventCount++;

    auto *pkt = new Dnp3Packet(isRetransmission ? "retransmittedEventReport" : "eventReport");
    pkt->setMeterId(par("meterId").intValue());
    pkt->setSeq(currentSeq);
    pkt->setMsgType("EVENT_REPORT");

    if (!isRetransmission) {
        currentPacketGenTime = simTime();
    }

    pkt->setGenTime(currentPacketGenTime);
    pkt->setRetransmitted(isRetransmission);

    pkt->setByteLength(eventBytes);

    cGate *outGate = gate("interface$o");
    simtime_t txDelay = 0;
    cChannel *ch = outGate->getTransmissionChannel();
    if (ch != nullptr) {
        simtime_t finishTime = ch->getTransmissionFinishTime();
        if (finishTime > simTime())
            txDelay = finishTime - simTime();
    }

    sendDelayed(pkt, txDelay, outGate);

    EV << "Smart meter " << par("meterId").intValue()
       << (isRetransmission ? " retransmitted " : " sent ")
       << "EVENT_REPORT seq=" << currentSeq
       << " size=" << eventBytes
       << " bytes, genTime=" << currentPacketGenTime
       << "\n";
}

void DNP3SmartMeter::sendTcpAck(int meterId, int seqNumber)
{
    auto *pkt = new Dnp3Packet("tcpAck");
    pkt->setMeterId(meterId);
    pkt->setSeq(seqNumber);
    pkt->setMsgType("TCP_ACK");

    // Updated TCP ACK size
    pkt->setByteLength(58);

    cGate *outGate = gate("interface$o");

    simtime_t txDelay = 0;
    cChannel *ch = outGate->getTransmissionChannel();

    if (ch != nullptr) {
        simtime_t finishTime = ch->getTransmissionFinishTime();
        if (finishTime > simTime())
            txDelay = finishTime - simTime();
    }

    sendDelayed(pkt, txDelay, outGate);

    EV << "Smart meter "
       << meterId
       << " sent TCP_ACK for seq="
       << seqNumber
       << " size=58 bytes\n";
}

void DNP3SmartMeter::handleMessage(cMessage *msg)
{
    //checking Every aggregationWindow seconds, send whatever is in the buffer.
    if (msg == aggregationTimer) {
        sendAggregatedReport();

        scheduleAt(simTime() + aggregationWindow, aggregationTimer);
        return;
    }

    if (msg == eventTimer) {
        if (!waitingForAck && packetsSent < totalPackets) {
            currentSeq = seq;
            waitingForAck = true;

            sendEventReport(false);
            scheduleAt(simTime() + ackTimeout, ackTimer);
        }

        simtime_t nextEventTime = simTime() + par("eventInterval").doubleValue();
        if (packetsSent < totalPackets && nextEventTime < stopGenerationTime)
            scheduleAt(nextEventTime, eventTimer);

        return;
    }

    if (msg == ackTimer) {
        if (waitingForAck) {
            EV << "ACK timeout at smart meter " << par("meterId").intValue()
               << " for seq=" << currentSeq << ", retransmitting event report\n";

            sendEventReport(true);
            scheduleAt(simTime() + ackTimeout, ackTimer);
        }
        return;
    }

    auto *pkt = check_and_cast<Dnp3Packet *>(msg);
    const char *type = pkt->getMsgType();

    //check if it is an adaptive policy packet and handle it
    if (strcmp(pkt->getMsgType(), "ADAPTIVE_POLICY") == 0) {

        aggregationWindow = pkt->par("aggregationWindow").doubleValue();
        maxEventsPerReport = (int)pkt->par("maxEventsPerReport").longValue();
        ackTimeout = pkt->par("ackTimeout").doubleValue();

        EV << "Meter " << par("meterId").intValue()
           << " received adaptive policy: aggregationWindow="
           << aggregationWindow
           << " maxEventsPerReport="
           << maxEventsPerReport
           << " ackTimeout="
           << ackTimeout
           << "\n";

        delete pkt;
        return;
    }


    //ack and confirmation check
    if (strcmp(type, "ACK") == 0 && pkt->getSeq() == currentSeq) {
        waitingForAck = false;
        cancelEvent(ackTimer);
        packetsSent++;
        seq++;
        currentPacketGenTime = -1;

        EV << "Smart meter " << par("meterId").intValue()
           << " received ACK for seq=" << pkt->getSeq() << "\n";
    }
    else if (strcmp(type, "CONFIRM") == 0) {
        EV << "Smart meter " << par("meterId").intValue()
           << " received CONFIRM for seq=" << pkt->getSeq() << "\n";

        sendTcpAck(pkt->getMeterId(), pkt->getSeq());
    }

    delete pkt;
}

void DNP3SmartMeter::sendAggregatedReport()
{
    if (bufferedEvents <= 0) {
        return;
    }

    auto *pkt = new Dnp3Packet("eventReport");
    pkt->setMsgType("EVENT_REPORT");
    pkt->setMeterId(par("meterId").intValue());
    pkt->setSeq(seq++);
    pkt->setGenTime(simTime());

    int eventBytes = par("eventBytes").intValue();

    // One aggregated report carries multiple generated events
    pkt->setByteLength(eventBytes * bufferedEvents);

    pkt->setRetransmitted(false);

    EV << "Meter " << par("meterId").intValue()
       << " sending aggregated report with "
       << bufferedEvents
       << " events, size="
       << pkt->getByteLength()
       << " bytes\n";

    send(pkt, "interface$o");

    bufferedEvents = 0;
}

void DNP3SmartMeter::finish()
{
    recordScalar("retransmissions", retransmissionCount);
    recordScalar("generatedEventPackets", generatedEventCount);

    cancelAndDelete(ackTimer);
    cancelAndDelete(eventTimer);

    //cleanup aggregation window
    cancelAndDelete(aggregationTimer);
    aggregationTimer = nullptr;
}
