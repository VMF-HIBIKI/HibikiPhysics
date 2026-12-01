#include <HibikiPhysics/WorkStealingThreadPool.h>
#include <atomic>
#include <iostream>

namespace
{
std::atomic<unsigned> sEntered{0};
std::atomic<unsigned> sExited{0};
std::size_t			  sFailAt = 0;
struct InjectedFailure
{
};
} // namespace

namespace HibikiPhysics::PoolStartupTest
{
void BeforeStart(std::size_t inLane)
{
	if (inLane == sFailAt)
		throw InjectedFailure{};
}

void ThreadEntered() noexcept
{
	++sEntered;
}

void ThreadExited() noexcept
{
	++sExited;
}
} // namespace HibikiPhysics::PoolStartupTest

int main()
{
	for (std::size_t round = 0; round < 16; ++round)
	{
		for (sFailAt = 1; sFailAt < 5; ++sFailAt)
		{
			sEntered = 0;
			sExited = 0;
			try
			{
				const HibikiPhysics::WorkStealingThreadPool pool({5});
				return 1;
			}
			catch (const InjectedFailure &)
			{
				if (sEntered != sFailAt - 1 || sExited != sEntered)
				{
					std::cerr << "Incomplete rollback before lane " << sFailAt << '\n';
					return 1;
				}
			}
		}
	}
}
