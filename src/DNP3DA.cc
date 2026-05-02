#include <omnetpp.h>
#include "DNP3DA.h"
#include "DNP3Packet_m.h"
#include <cstring>
#include "DNP3DecisionTreeRules.h"
#include <algorithm>
#include <cmath>
#include "Concatenator.h"


using namespace omnetpp;

// structure, it added for adaption
struct AdaptivePolicy {
    double aggregationWindow;
    int maxEventsPerReport;
    double ackTimeout;
};


// the adaption policy
AdaptivePolicy getAdaptivePolicy(std::string state) {
    AdaptivePolicy policy;

    if (state == "Normal") {
        policy.aggregationWindow = 1.0;
        policy.maxEventsPerReport = 1;
        policy.ackTimeout = 2.0;
    }
    else if (state == "Warning") {
        policy.aggregationWindow = 3.0;
        policy.maxEventsPerReport = 3;
        policy.ackTimeout = 3.0;
    }
    else if (state == "Congested") {
        policy.aggregationWindow = 5.0;
        policy.maxEventsPerReport = 5;
        policy.ackTimeout = 4.0;
    }
    else {
        policy.aggregationWindow = 1.0;
        policy.maxEventsPerReport = 1;
        policy.ackTimeout = 1.0;
    }

    return policy;
}

Define_Module(DNP3DA);

void DNP3DA::initialize()
{
    numMeters = par("numMeters");
    processingDelay = par("processingDelay");
    packetDelaySignal = registerSignal("packetDelay");

    //adaption part
    adaptiveEnabled = par("adaptiveEnabled").boolValue();
    controlWindow = par("controlWindow");

    if (adaptiveEnabled) {
        controlTimer = new cMessage("controlTimer");
        scheduleAt(simTime() + controlWindow, controlTimer);
    }

}

void DNP3DA::sendControlMessage(const char *name, const char *type, int meterId, int seq, int bytes)
{
    auto *pkt = new Dnp3Packet(name);
    pkt->setMsgType(type);
    pkt->setMeterId(meterId);
    pkt->setSeq(seq);
    pkt->setByteLength(bytes);

    if (strcmp(type, "ACK") == 0)
        ackBytesTotal += bytes;
    else if (strcmp(type, "CONFIRM") == 0)
        confirmBytesTotal += bytes;

    cGate *outGate = gate("interface$o");

    simtime_t txDelay = processingDelay;

    cChannel *ch = outGate->getTransmissionChannel();
    if (ch != nullptr) {
        simtime_t finishTime = ch->getTransmissionFinishTime();
        if (finishTime > simTime())
            txDelay += (finishTime - simTime());
    }

    sendDelayed(pkt, txDelay, outGate);
}

//sending policy to smart meter function
void DNP3DA::sendPolicyToMeters(double aggregationWindow, int maxEventsPerReport, double ackTimeout)
{
    for (int meterId = 0; meterId < numMeters; meterId++) {

        auto *pkt = new Dnp3Packet("adaptivePolicy");
        pkt->setMsgType("ADAPTIVE_POLICY");
        pkt->setMeterId(meterId);
        pkt->setSeq(-1);

        // Small control message size
        pkt->setByteLength(80);

        pkt->addPar("aggregationWindow") = aggregationWindow;
        pkt->addPar("maxEventsPerReport") = maxEventsPerReport;
        pkt->addPar("ackTimeout") = ackTimeout;

        cGate *outGate = gate("interface$o");

        simtime_t txDelay = processingDelay;

        cChannel *ch = outGate->getTransmissionChannel();
        if (ch != nullptr) {
            simtime_t finishTime = ch->getTransmissionFinishTime();
            if (finishTime > simTime())
                txDelay += (finishTime - simTime());
        }

        EV << "DA sending adaptive policy to meter "
           << meterId
           << " aggregationWindow=" << aggregationWindow
           << " maxEventsPerReport=" << maxEventsPerReport
           << " ackTimeout=" << ackTimeout
           << "\n";

        sendDelayed(pkt, txDelay, outGate);
    }
}


void DNP3DA::handleMessage(cMessage *msg)
{

   // First check if this is the adaptive control timer
    if (msg == controlTimer) {
        runAdaptiveControl();

        scheduleAt(simTime() + controlWindow, controlTimer);
        return;
    }

    // Then handle normal DNP3 packets
    auto *pkt = dynamic_cast<Dnp3Packet *>(msg);
    if (!pkt) {
        delete msg;
        return;
    }

    if (strcmp(pkt->getMsgType(), "EVENT_REPORT") == 0) {

        receivedEventCount++;
        windowReceivedPackets++;


        eventBytesTotal += pkt->getByteLength();

        simtime_t delay = simTime() - pkt->getGenTime();
        emit(packetDelaySignal, delay);

        // Store delay for current control window
        windowDelays.push_back(delay.dbl());

        // Count retransmitted packets in this window
        if (pkt->getRetransmitted()) {
            windowRetransmittedPackets++;
        }


        // Estimate missing packets using sequence numbers
        int meterId = pkt->getMeterId();
        int seq = pkt->getSeq();

        if (lastSeqByMeter.find(meterId) != lastSeqByMeter.end()) {
            int lastSeq = lastSeqByMeter[meterId];

            if (seq > lastSeq + 1) {
                windowMissingPackets += (seq - lastSeq - 1);
            }
        }

        if (lastSeqByMeter.find(meterId) == lastSeqByMeter.end() || seq > lastSeqByMeter[meterId]) {
            lastSeqByMeter[meterId] = seq;
        }



        EV << "DA received EVENT_REPORT from meter "
           << pkt->getMeterId()
           << " seq=" << pkt->getSeq()
           << " size=" << pkt->getByteLength()
           << " bytes"
           << " delay=" << delay
           << " retransmitted=" << (pkt->getRetransmitted() ? "true" : "false")
           << "\n";

        sendControlMessage("ack", "ACK", pkt->getMeterId(), pkt->getSeq(), 68);
        sendControlMessage("confirm", "CONFIRM", pkt->getMeterId(), pkt->getSeq(), 58);
    }
    else if (strcmp(pkt->getMsgType(), "TCP_ACK") == 0) {

        tcpAckBytesTotal += pkt->getByteLength();

        EV << "DA received TCP_ACK from meter "
           << pkt->getMeterId()
           << " seq=" << pkt->getSeq()
           << " size=" << pkt->getByteLength()
           << " bytes\n";
    }

    delete pkt;
}

//function to calculate the P95
double DNP3DA::calculateP95(std::vector<double> values)
{
    if (values.empty()) {
        return 0.0;
    }

    std::sort(values.begin(), values.end());

    int index = (int)std::ceil(0.95 * values.size()) - 1;

    if (index < 0) {
        index = 0;
    }

    if (index >= (int)values.size()) {
        index = values.size() - 1;
    }

    return values[index];
}


void DNP3DA::runAdaptiveControl()
{
    // If there are not enough packets in this window, do not make a decision
    if (windowDelays.size() < 5) {
        EV << "Not enough samples for adaptive decision at "
           << simTime()
           << ". Keeping current policy.\n";

        // Reset only the current window counters
        windowDelays.clear();
        windowReceivedPackets = 0;
        windowRetransmittedPackets = 0;
        windowMissingPackets = 0;

        return;
    }

    double NumMeters = numMeters;

    // Calculate MeanDelay
    double delaySum = 0.0;
    for (double d : windowDelays) {
        delaySum += d;
    }

    double MeanDelay = delaySum / windowDelays.size();

    // Calculate P95Delay
    double P95Delay = calculateP95(windowDelays);

    // Retransmissions in this window
    double TotalRetransmissionCount = windowRetransmittedPackets;

    // Packet loss ratio estimate using missing sequence numbers
    double TotalPacketLossRatio = 0.0;
    int expectedPackets = windowReceivedPackets + windowMissingPackets;

    if (expectedPackets > 0) {
        TotalPacketLossRatio = (double)windowMissingPackets / expectedPackets;
    }

    // set queue length to 0 until we connect it from the Concatenator
    double AvgQueueLength = 0.0;

    // Replace "concentrator" with the exact submodule name in your topology NED file
    cModule *concModule = getParentModule()->getSubmodule("concentrator");

    if (concModule != nullptr) {
        Concatenator *conc = check_and_cast<Concatenator *>(concModule);
        AvgQueueLength = conc->getAndResetAvgQueueLength();
    }
    else {
        EV << "Warning: Concatenator module not found. AvgQueueLength set to 0.\n";
    }

    // Use the exported Decision Tree rules
    std::string state = predictNetworkState(
        NumMeters,
        MeanDelay,
        P95Delay,
        AvgQueueLength,
        TotalRetransmissionCount,
        TotalPacketLossRatio
    );

    // Convert predicted state to adaptive policy
    AdaptivePolicy policy = getAdaptivePolicy(state);

    EV << "Adaptive decision at " << simTime()
       << " | State=" << state
       << " | MeanDelay=" << MeanDelay
       << " | P95Delay=" << P95Delay
       << " | AvgQueueLength=" << AvgQueueLength
       << " | Retransmissions=" << TotalRetransmissionCount
       << " | PacketLossRatio=" << TotalPacketLossRatio
       << " | AggregationWindow=" << policy.aggregationWindow
       << " | MaxEventsPerReport=" << policy.maxEventsPerReport
       << " | AckTimeout=" << policy.ackTimeout
       << "\n";


     sendPolicyToMeters(policy.aggregationWindow,
                        policy.maxEventsPerReport,
                        policy.ackTimeout);

    // Reset current-window metrics after decision
    windowDelays.clear();
    windowReceivedPackets = 0;
    windowRetransmittedPackets = 0;
    windowMissingPackets = 0;
}


void DNP3DA::finish()
{
    recordScalar("receivedEventPackets", receivedEventCount);
    recordScalar("eventBytesTotal", eventBytesTotal);
    recordScalar("ackBytesTotal", ackBytesTotal);
    recordScalar("confirmBytesTotal", confirmBytesTotal);
    recordScalar("tcpAckBytesTotal", tcpAckBytesTotal);
}

