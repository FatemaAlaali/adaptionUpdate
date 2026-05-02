//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see http://www.gnu.org/licenses/.
//

package basicbaseline;

simple DNP3DA
{
    parameters:
        int numMeters;
        double processingDelay @unit(s) = default(10ms);
        @signal[packetDelay];
        @statistic[packetDelay](title="Packet Delay"; source=packetDelay; record=vector,mean,max,min);

        //added for adaption
        bool adaptiveEnabled = default(false);
        double controlWindow @unit(s) = default(5s);

    gates:
        inout interface;
}