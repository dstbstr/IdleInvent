#pragma once

#include "GE/Economy/Wallet.h"

namespace GE {
	struct IStrategy;
	struct ParticipantState {
		IStrategy* Strategy{};
		Wallet Wallet{};
	};
}