#pragma once
#include <string>

inline std::string predictNetworkState(
    double NumMeters,
    double MeanDelay,
    double P95Delay,
    double AvgQueueLength,
    double TotalRetransmissionCount,
    double TotalPacketLossRatio
) {
    if (AvgQueueLength <= 24.9708003998) {
        return "Normal";
    } else {
        if (AvgQueueLength <= 38.1692008972) {
            if (TotalPacketLossRatio <= 0.2061366588) {
                if (AvgQueueLength <= 35.3376178741) {
                    if (TotalRetransmissionCount <= 0.5000000000) {
                        return "Warning";
                    } else {
                        return "Warning";
                    }
                } else {
                    if (P95Delay <= 0.8899627030) {
                        return "Congested";
                    } else {
                        return "Warning";
                    }
                }
            } else {
                return "Congested";
            }
        } else {
            return "Congested";
        }
    }
}
