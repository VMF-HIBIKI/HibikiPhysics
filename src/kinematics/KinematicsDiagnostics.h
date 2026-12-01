#pragma once

#include <HibikiPhysics/MultibodyKinematics.h>

namespace HibikiPhysics::detail
{
KinematicsDiagnostics DiagnoseKinematics(KinematicsResult inResult, const KinematicsDiagnosticOptions &inOptions);
}
