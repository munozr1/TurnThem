#include "tt/bot_client.h"
#include "tt/bot.h"

namespace tt {

BotClient::BotClient(std::unique_ptr<Link> link, uint64_t seed, double place_every_s)
    : link_(std::move(link)), rng_(seed), place_every_s_(place_every_s) {}

bool BotClient::finished() const {
    return view_.result().has_value() || link_->status() == LinkStatus::Closed;
}

void BotClient::Leave() {
    link_->Send(MsgLeaveMatch{});
}

void BotClient::Pump(double now_s) {
    link_->Pump(now_s);
    if (!asked_ && link_->status() == LinkStatus::Connected) {
        link_->Send(MsgFindMatch{});
        asked_ = true;
    }
    ServerMsg msg;
    while (link_->Receive(msg)) view_.OnMessage(msg, now_s);
    view_.Update(now_s);
    if (view_.TakeRejection()) rejected_++;

    if ((view_.phase() != MatchView::Phase::Running && view_.phase() != MatchView::Phase::Countdown) ||
        now_s < next_place_) return;
    next_place_ = now_s + place_every_s_;
    std::array<WeaponType, kHandSize> hand;
    for (int i = 0; i < kHandSize; ++i) {
        const auto& slot = view_.hand()[i];
        hand[i] = slot.pending ? WeaponType::Count : slot.type.value_or(WeaponType::Count);
    }
    const auto response = CompanyResponse(view_.side(), view_.infantry(), hand);
    const uint8_t first = response ? response->slot : (uint8_t)(rng_() % kHandSize);
    for (uint8_t i = 0; i < kHandSize; i++) {
        const uint8_t slot = (uint8_t)((first + i) % kHandSize);
        const int lane = response && i == 0 ? response->col : kCols / 2;
        if (i == 0 && response && !view_.CanAfford(hand[slot])) return;
        const auto choice = hand[slot] == WeaponType::SignalJam ? ChooseSignalTarget(view_.side(), view_.infantry()) :
            ChooseBotPlacement(view_.grid(), view_.side(), rng_, [&](int col, int row) {
                return view_.CheckPlace(slot, col, row) == PlaceError::Ok;
            }, lane);
        if (!choice) continue;
        if (auto request = view_.RequestPlace(slot, choice->col, choice->row)) {
            link_->Send(*request);
            placed_++;
            return;
        }
    }
}

} // namespace tt
