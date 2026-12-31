#pragma once

#include <Platform/NumTypes.h>

#include <map>
#include <stdexcept>
#include <string>

namespace GE {

	class Wallet {
		std::map<std::string, f64> m_Balances{};

	public:
		bool CanAfford(const Wallet& costs) const {
			bool hasCost = false;
			for (const auto& [name, cost] : costs.m_Balances) {
				hasCost |= cost > 0.0;
				if (!m_Balances.contains(name) || m_Balances.at(name) < cost) {
					return false;
				}
			}
			if(!hasCost) throw std::invalid_argument("Empty cost provided");
			return true;
		}

		f64 GetBalance(const std::string& name) const {
			auto found = m_Balances.find(name);
			return found == m_Balances.end() ? 0.0 : found->second;
		}

		// Stays valid until the wallet is assigned, moved or destroyed; null when there is no such balance.
		f64* FindBalance(const std::string& name) {
			auto found = m_Balances.find(name);
			return found == m_Balances.end() ? nullptr : &found->second;
		}

		void SetBalance(const std::string& name, f64 amount) {
			m_Balances[name] = amount;
		}

		void AddBalance(const std::string& name, f64 amount) {
			m_Balances[name] += amount;
		}

		void AddBalance(const Wallet& other) {
			for (auto& [name, balance] : other.m_Balances) {
				m_Balances[name] += balance;
			}
		}

		void SubtractBalance(const Wallet& costs) {
			if (!CanAfford(costs)) {
				throw std::invalid_argument("Insufficient funds");
			}
			for (const auto& [name, cost] : costs.m_Balances) {
				m_Balances[name] -= cost;
			}
		}

		auto cbegin() const { return m_Balances.cbegin(); }
		auto cend() const { return m_Balances.cend(); }
		auto begin() { return m_Balances.begin(); }
		auto end() { return m_Balances.end(); }
	};

	using PurchaseCost = Wallet;
}