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
    if (view_.TakeTacticRejection()) rejected_++;
    if (view_.TakeTrenchReleaseRejection()) rejected_++;

    if ((view_.phase() != MatchView::Phase::Running && view_.phase() != MatchView::Phase::Countdown) ||
        now_s < next_place_) return;
    next_place_ = now_s + place_every_s_;
    if (view_.phase() == MatchView::Phase::Running && now_s >= next_tactic_) {
        if (const auto release = ChooseBotTrenchRelease(view_.grid(), view_.side(), view_.infantry(), view_.weapons(),
                                                        view_.trenches(), view_.tactics())) {
            if (auto request = view_.RequestTrenchRelease(release->soldier_id, release->trench_id)) {
                link_->Send(*request);
                next_tactic_ = now_s + 2.0;
                return;
            }
        }
        if (const auto tactic = ChooseBotTactic(view_.grid(), view_.side(), view_.infantry(), view_.weapons(),
                                                view_.tactics(), view_.elixir())) {
            if (auto request = view_.RequestTactic(tactic->type, tactic->col, tactic->row)) {
                link_->Send(*request);
                next_tactic_ = now_s + 2.0;
                return;
            }
        }
    }
    const uint8_t first = (uint8_t)(rng_() % kHandSize);
    for (uint8_t i = 0; i < kHandSize; i++) {
        const uint8_t slot = (uint8_t)((first + i) % kHandSize);
        const auto choice = ChooseBotPlacement(view_.grid(), view_.side(), rng_, [&](int col, int row) {
            return view_.CheckPlace(slot, col, row) == PlaceError::Ok;
        });
        if (!choice) continue;
        if (auto request = view_.RequestPlace(slot, choice->col, choice->row)) {
            link_->Send(*request);
            placed_++;
            return;
        }
    }
}

} // namespace tt
