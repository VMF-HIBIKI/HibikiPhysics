#pragma once

#include <HibikiPhysics/FreeRigidStep.h>
#include <string_view>

namespace HibikiPhysics::Detail
{
void ValidateRigidNewtonConfig(const RigidNewtonConfig &inConfig, std::string_view inContext = "rigid Newton configuration");
}
