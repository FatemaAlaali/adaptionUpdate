#ifndef CONCATENATOR_H
#define CONCATENATOR_H

#include <omnetpp.h>
#include "DNP3Packet_m.h"

using namespace omnetpp;

class Concatenator : public cSimpleModule
{
  public:
  // DA will call this every control window
  double getAndResetAvgQueueLength();

  private:
    cQueue daQueue;
    cMessage *endTxEvent = nullptr;
    bool daBusy = false;
    int maxQueueSize = 50;
    int droppedPackets = 0;
    simsignal_t queueLengthSignal;

    // Added for live average queue length
    double queueArea = 0.0;
    int currentQueueLength = 0;
    simtime_t lastQueueUpdateTime;
    simtime_t queueWindowStartTime;

    void updateQueueArea();

  protected:
    virtual void initialize() override;
    virtual void handleMessage(cMessage *msg) override;
    virtual void finish() override;

    void enqueueFromMeter(Dnp3Packet *pkt);
    void startNextTransmissionToDA();
    void forwardToMeter(Dnp3Packet *pkt);
};

#endif
