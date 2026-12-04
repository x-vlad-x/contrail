#pragma once

#include "attach.hpp"
#include "forward.hpp"
#include "media/voice_recorder.hpp"

#include <map>
#include <optional>

namespace Contrail {

struct SavedChat {
  Td::ChatId chat = 0;
  std::int32_t topic = 0;
  std::int64_t message = 0;
  double y = 0.;
};

struct AccountContext {
  AccountContext(int slot, Td::Store &store) : slot(slot), store(store) {}

  [[nodiscard]] Td::Client &client() const { return store.client(); }

  const int slot;
  Td::Store &store;
  Td::Lifetime asyncLifetime;
  std::optional<SavedChat> saved;
  std::string pendingLink;
  std::map<std::pair<Td::ChatId, std::int32_t>, ForwardDraft> forwardDrafts;
  std::map<std::pair<Td::ChatId, std::int32_t>, AttachDraft> attachDrafts;
  std::unique_ptr<VoiceRecorder> recorder;
};

}  // namespace Contrail
