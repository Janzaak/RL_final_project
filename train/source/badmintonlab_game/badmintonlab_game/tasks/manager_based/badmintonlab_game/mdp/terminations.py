# Copyright (c) 2022-2025, The Isaac Lab Project Developers (https://github.com/isaac-sim/IsaacLab/blob/main/CONTRIBUTORS.md).
# All rights reserved.
#
# SPDX-License-Identifier: BSD-3-Clause

from __future__ import annotations

from typing import TYPE_CHECKING

import torch

if TYPE_CHECKING:
    from isaaclab.envs import ManagerBasedRLEnv


def rally_resolved(env: ManagerBasedRLEnv) -> torch.Tensor:
    """End a two-player rally after its result reward has been determined."""
    return env.rally_resolved


def any_robot_fallen(
    env: ManagerBasedRLEnv,
    minimum_height: float = 0.45,
    max_tilt_deg: float = 60.0,
) -> torch.Tensor:
    """Training-only shaping: end the episode as soon as either robot falls.

    The evaluation rules do not score falls; terminating here (together with the fall cost) only
    removes the "lie down / dive" local optimum during training.
    """
    from isaaclab.managers import SceneEntityCfg

    from .rewards import robot_fallen

    return robot_fallen(env, SceneEntityCfg("robot_0"), minimum_height, max_tilt_deg) | robot_fallen(
        env, SceneEntityCfg("robot_1"), minimum_height, max_tilt_deg
    )
