// wb_bot_pair_rally: the front bot of a pair waits for its partner before it enters an enemy point. In six full Shore
// matches a lone attacker took a point with one defender in 40 % of the tries, two attackers in 58 %.
// The wait lives only while the partner keeps coming, so it needs no time limit of its own. Pure logic, no engine types.
#pragma once

namespace WarsBots {

enum class RallyEnd { None, Joined, Stopped, Gone };
inline const char* RallyEndName(RallyEnd e)
{ return e == RallyEnd::Joined ? "joined" : e == RallyEnd::Stopped ? "stopped" : e == RallyEnd::Gone ? "gone" : "none"; }

struct RallyView
{
	int target = 0;
	bool enemyPoint = false;  // held by the other team: somebody may defend it
	bool mate = false;        // a living partner with the same capture order
	float mine = 0;           // metres to the point
	float mates = 0;          // the partner's metres to the point
	float gap = 0;            // metres between the two
};

class BotPairRally
{
public:
	void Reset() { *this = BotPairRally(); }
	bool Waiting() const { return m_waiting; }
	float Waited(float now) const { return now - m_since; }
	RallyEnd End() const { return m_end; }

	// true = stand here this tick. One wait per life and target.
	bool Update(float now, const RallyView& v)
	{
		if (v.target != m_target) { Reset(); m_target = v.target; }
		m_end = RallyEnd::None;
		if (m_done) return false;
		if (!m_waiting)
		{
			if (!v.enemyPoint || !v.mate || v.mine < 45.f || v.mine > 80.f || v.mates <= v.mine || v.gap <= 30.f || v.gap > 150.f) return false;
			m_waiting = true; m_since = m_progressAt = m_last = now; m_best = v.gap;
			return true;
		}
		// A fight or a door took the ticks in between: judge the partner's progress from here.
		if (now - m_last > 1.f) { m_progressAt = now; m_best = v.gap; }
		m_last = now;
		if (v.gap < m_best - 5.f) { m_best = v.gap; m_progressAt = now; }
		if (!v.mate || !v.enemyPoint) return Finish(RallyEnd::Gone);
		if (v.gap <= 20.f) return Finish(RallyEnd::Joined);
		if (now - m_progressAt > 4.f) return Finish(RallyEnd::Stopped);
		return true;
	}

private:
	bool Finish(RallyEnd e) { m_end = e; m_done = true; m_waiting = false; return false; }
	int m_target = 0;
	bool m_waiting = false, m_done = false;
	float m_since = 0, m_last = 0, m_progressAt = 0, m_best = 0;
	RallyEnd m_end = RallyEnd::None;
};

} // namespace WarsBots
