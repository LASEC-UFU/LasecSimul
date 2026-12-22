// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ipc/Protocol.hpp"
namespace lasecsimul::session {class SimulationSession;}
namespace lasecsimul::app {
ipc::OutgoingResponse loadCheckedMcuGroup(session::SimulationSession&,const ipc::IncomingMessage&);
}
