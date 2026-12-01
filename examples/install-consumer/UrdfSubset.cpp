#include <HibikiPhysics/SceneFormatAdapter.h>

#include <iostream>

int main()
{
	using namespace HibikiPhysics;
	const auto result = ImportScene({"urdf", "memory:pendulum", R"(
<robot name="pendulum">
  <link name="base"/><link name="arm"/>
  <joint name="pivot" type="revolute">
    <parent link="base"/><child link="arm"/><axis xyz="0 1 0"/>
    <limit lower="-1.5" upper="1.5" effort="5" velocity="2"/>
  </joint>
</robot>)"});
	if (!result.mScene)
	{
		for (const auto &diagnostic : result.mReport.mDiagnostics)
		{
			const auto &location = diagnostic.mLocation;
			std::cerr << location.mSourceId << ':' << location.mLine.value_or(0) << ':' << location.mColumn.value_or(0) << ' ' << location.mPath << ' ' << diagnostic.mMessage << '\n';
		}
		return 1;
	}
	const auto &scene = *result.mScene;
	const auto	links = scene.GetLinks();
	if (links.size() != 2 || scene.GetJoints().size() != 1)
		return 1;
	const auto &joint = scene.GetJoints().front();
	const auto	axis = joint.mAxis.value();
	std::cout << scene.GetProvenance().mSourceId << " via " << scene.GetProvenance().mAdapterId
			  << ", root " << links[scene.GetRoot()].mName << ", " << links[joint.mParent].mName << " -> " << links[joint.mChild].mName
			  << ", axis (" << axis.mX << ", " << axis.mY << ", " << axis.mZ << ")\n";
}
