#pragma once

#include "Iduel/IduelTypes.h"
#include "Iduel/Economy/Wallet.h"

namespace Iduel {
	struct IStrategy;
	struct ParticipantState {
		IStrategy* Strategy{};
		Wallet Wallet{};
	};
}