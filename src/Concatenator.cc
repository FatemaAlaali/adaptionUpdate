#include "Concatenator.h"
#include "DNP3Packet_m.h"
#include <cstring>

Define_Module(Concatenator);

void Concatenator::initialize()
{
    endTxEvent = new cMessage("endTxEvent");
    daBusy = false;
    queueLengthSignal = registerSignal("queueLength");
    emit(queueLengthSignal, daQueue.getLength());

    // Added for live queue average
    currentQueueLength = daQueue.getLength();
    lastQueueUpdateTime = simTime();
    queueWindowStartTime = simTime();
}

void Concatenator::updateQueueArea()
{
    simtime_t now = simTime();

    queueArea += currentQueueLength * (now - lastQueueUpdateTime).dbl();

    lastQueueUpdateTime = now;
}

double Concatenator::getAndResetAvgQueueLength()
{
    // Update area until current simulation time
    updateQueueArea();

    double duration = (simTime() - queueWindowStartTime).dbl();

    double avgQueueLength = 0.0;

    if (duration > 0) {
        avgQueueLength = queueArea / duration;
    }

    // Reset for next adaptive window
    queueArea = 0.0;
    queueWindowStartTime = simTime();
    lastQueueUpdateTime = simTime();
    currentQueueLength = daQueue.getLength();

    return avgQueueLength;
}

void Concatenator::enqueueFromMeter(Dnp3Packet *pkt)
{
    if (daQueue.getLength() >= maxQueueSize) {
        droppedPackets++;

        EV << "Concatenator dropped packet from meter "
           << pkt->getMeterId()
           << " type=" << pkt->getMsgType()
           << " seq=" << pkt->getSeq()
           << " because queue is full\n";

        delete pkt;
        return;
    }

    updateQueueArea();

    daQueue.insert(pkt);
    currentQueueLength = daQueue.getLength();

    emit(queueLengthSignal, daQueue.getLength());

    EV << "Concatenator received packet from meter "
       << pkt->getMeterId()
       << " type=" << pkt->getMsgType()
       << " seq=" << pkt->getSeq() << "\n";

    if (!daBusy) {
        startNextTransmissionToDA();
    }
}

void Concatenator::startNextTransmissionToDA()
{
    if (daQueue.isEmpty()) {
        daBusy = false;
        return;
    }

    updateQueueArea();

    auto *pkt = check_and_cast<Dnp3Packet *>(daQueue.pop());
    currentQueueLength = daQueue.getLength();

    emit(queueLengthSignal, daQueue.getLength());

    cGate *outGate = gate("DAInterface$o");

    EV << "Concatenator sent packet immediately to DA: meter="
       << pkt->getMeterId()
       << " type=" << pkt->getMsgType()
       << " seq=" << pkt->getSeq() << "\n";

    send(pkt, outGate);
    daBusy = true;

    cChannel *ch = outGate->getTransmissionChannel();
    if (ch != nullptr) {
        simtime_t finishTime = ch->getTransmissionFinishTime();
        if (finishTime > simTime()) {
            scheduleAt(finishTime, endTxEvent);
        } else {
            scheduleAt(simTime(), endTxEvent);
        }
    } else {
        scheduleAt(simTime(), endTxEvent);
    }
}

void Concatenator::forwardToMeter(Dnp3Packet *pkt)
{
    int meterId = pkt->getMeterId();

    if (meterId < 0 || meterId >= gateSize("MeterInterface")) {
        delete pkt;
        return;
    }

    cGate *outGate = gate("MeterInterface$o", meterId);

    simtime_t txDelay = 0;
    cChannel *ch = outGate->getTransmissionChannel();
    if (ch != nullptr) {
        simtime_t finishTime = ch->getTransmissionFinishTime();
        if (finishTime > simTime())
            txDelay = finishTime - simTime();
    }

    EV << "Concatenator forwarded packet from DA to meter "
       << meterId
       << " type=" << pkt->getMsgType()
       << " seq=" << pkt->getSeq() << "\n";

    sendDelayed(pkt, txDelay, outGate);
}

void Concatenator::handleMessage(cMessage *msg)
{
    if (msg == endTxEvent) {
        daBusy = false;
        startNextTransmissionToDA();
        return;
    }

    auto *pkt = check_and_cast<Dnp3Packet *>(msg);
    cGate *arrivalGate = pkt->getArrivalGate();

    if (!arrivalGate) {
        delete pkt;
        return;
    }

    const char *gateName = arrivalGate->getBaseName();

    if (strcmp(gateName, "MeterInterface") == 0) {
        enqueueFromMeter(pkt);
        return;
    }

    if (strcmp(gateName, "DAInterface") == 0) {
        forwardToMeter(pkt);
        return;
    }

    delete pkt;
}

void Concatenator::finish()
{
    recordScalar("droppedPackets", droppedPackets);
    cancelAndDelete(endTxEvent);

    while (!daQueue.isEmpty()) {
        auto *pkt = check_and_cast<cPacket *>(daQueue.pop());
        emit(queueLengthSignal, daQueue.getLength());
        delete pkt;
    }
}
