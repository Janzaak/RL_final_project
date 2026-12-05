"""Measure falls / serves / receives of one TorchScript policy in self-play, in either env.

Runs unchanged in the training env (rl_train venv, task BadmintonLab-Game, dt 5 ms x4)
and the evaluation env (rl_test venv, task BadmintonLab-Game-Play, dt 1 ms x20), so the
two can be compared directly.

    python compare_fall.py --task BadmintonLab-Game      --policy policy.pt --out train.json
    python compare_fall.py --task BadmintonLab-Game-Play --policy policy.pt --out test.json
"""

import argparse
import json
import sys

from isaaclab.app import AppLauncher

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--task", required=True)
parser.add_argument("--policy", required=True, help="TorchScript policy used for BOTH players.")
parser.add_argument("--num_envs", type=int, default=64)
parser.add_argument("--max_steps", type=int, default=2000, help="Control steps (50 Hz).")
parser.add_argument("--seed", type=int, default=42)
parser.add_argument("--fall_height", type=float, default=0.45, help="Root height (m) below which a robot counts as fallen.")
parser.add_argument("--fall_tilt_cos", type=float, default=0.5, help="Fallen if -gravity_b.z < this (tilt > 60 deg).")
parser.add_argument("--out", default=None)
parser.add_argument("--trace", type=int, default=0, help="Print per-step state of court 0 for this many steps.")
AppLauncher.add_app_launcher_args(parser)
parser.set_defaults(headless=True)
args_cli, hydra_args = parser.parse_known_args()
sys.argv = [sys.argv[0]] + hydra_args
app_launcher = AppLauncher(args_cli)
simulation_app = app_launcher.app

import gymnasium as gym
import torch

from isaaclab_tasks.utils.hydra import hydra_task_config

import badmintonlab_game.tasks  # noqa: F401


@hydra_task_config(args_cli.task, "")
def main(env_cfg, _agent_cfg):
    env_cfg.scene.num_envs = args_cli.num_envs
    env_cfg.seed = args_cli.seed
    if args_cli.device is not None:
        env_cfg.sim.device = args_cli.device
    env = gym.make(args_cli.task, cfg=env_cfg)
    u = env.unwrapped
    is_train = hasattr(u, "hit_count")  # training env keeps per-player hit counts
    dev = u.device
    n = u.num_envs
    print(f"[CMP] task={args_cli.task} train_env={is_train} sim.dt={u.cfg.sim.dt} decimation={u.cfg.decimation}")

    policy = torch.jit.load(args_cli.policy, map_location=dev).eval()
    robots = (u.scene["robot_0"], u.scene["robot_1"])
    shuttle = u.scene["shuttle"]
    origins_z = u.scene.env_origins[:, 2]
    ar = torch.arange(n, device=dev)

    def server_now():
        return (u.initial_hitter if is_train else u.next_hitter).clone().long()

    def hits_now():
        """(n, 2) bool: has player i made a valid hit in the current rally."""
        if is_train:
            return u.hit_count > 0
        lh = u.last_hitter
        s = server
        served_ = lh >= 0
        # Valid hits alternate starting with the server: after the receiver's hit last_hitter == 1 - s.
        recv = served_ & ((lh == 1 - s) | recv_seen)
        h = torch.zeros((n, 2), dtype=torch.bool, device=dev)
        h[ar, s] = served_
        h[ar, 1 - s] = recv
        return h

    def fallen_now():
        f = []
        for r in robots:
            z = r.data.root_pos_w[:, 2] - origins_z
            up = -r.data.projected_gravity_b[:, 2]
            f.append((z < args_cli.fall_height) | (up < args_cli.fall_tilt_cos))
        return torch.stack(f, dim=1)

    obs, _ = env.reset()
    server = server_now()
    served = torch.zeros(n, dtype=torch.bool, device=dev)
    recv_seen = torch.zeros(n, dtype=torch.bool, device=dev)
    fell_any = torch.zeros((n, 2), dtype=torch.bool, device=dev)
    server_fell_before = torch.zeros(n, dtype=torch.bool, device=dev)
    server_fell_after = torch.zeros(n, dtype=torch.bool, device=dev)
    serve_height = torch.full((n,), float("nan"), device=dev)
    steps_in_rally = torch.zeros(n, dtype=torch.long, device=dev)
    # Eval env only: did the shuttle reach the other half after the serve / after the receiver's hit,
    # and how many valid hits the rally had. Player 0 owns x < net_x, player 1 x >= net_x.
    net_x = float(u.cfg.court.net_x) if not is_train else 0.0
    serve_crossed = torch.zeros(n, dtype=torch.bool, device=dev)
    return_crossed = torch.zeros(n, dtype=torch.bool, device=dev)
    n_hits = torch.zeros(n, dtype=torch.long, device=dev)

    S = {k: 0 for k in ("rallies", "served", "received", "fall_any_robot_rally", "robot_rallies",
                        "server_fell_before_serve", "server_fell_after_serve", "receiver_fell",
                        "serve_over_1_15", "timeouts", "serve_crossed", "return_crossed",
                        "receiver_won", "server_won", "p0_won", "p1_won", "hits", "rally_3plus_hits")}
    serve_heights, rally_steps = [], []

    for step in range(args_cli.max_steps):
        if step < args_cli.trace:
            z = [float(r.data.root_pos_w[0, 2] - origins_z[0]) for r in robots]
            up = [float(-r.data.projected_gravity_b[0, 2]) for r in robots]
            sp = (shuttle.data.root_pos_w[0] - u.scene.env_origins[0]).tolist()
            hit_state = u.hit_count[0].tolist() if is_train else int(u.last_hitter[0])
            print(f"[TRACE] t={step:4d} server={int(server[0])} z0={z[0]:.2f} z1={z[1]:.2f} "
                  f"up0={up[0]:.2f} up1={up[1]:.2f} shuttle=({sp[0]:.2f},{sp[1]:.2f},{sp[2]:.2f}) "
                  f"hits={hit_state} served={bool(served[0])}", flush=True)
        with torch.inference_mode():
            a0 = policy(obs["player_0"]).float()
            a1 = policy(obs["player_1"]).float()
            out = env.step(torch.cat((a0, a1), dim=-1))
        if is_train:
            obs, _, terminated, truncated, info = out
            done = (terminated | truncated).bool()
            S["timeouts"] += int(truncated.sum())
        else:
            obs, info = out
            done = info["rally_resolved"].bool()

        # Note: for finished rallies the env has already reset internally, so per-step state below
        # belongs to the new rally; stats for `done` rallies use what was accumulated before.
        live = ~done
        steps_in_rally += 1
        if live.any():
            hits = hits_now()
            fallen = fallen_now()
            new_serve = live & hits[ar, server] & ~served
            sz = shuttle.data.root_pos_w[:, 2] - origins_z
            serve_height = torch.where(new_serve, sz, serve_height)
            served |= new_serve
            recv_seen |= live & hits[ar, 1 - server]
            fell_any |= fallen & live.unsqueeze(1)
            sf = fallen[ar, server] & live
            server_fell_before |= sf & ~served
            server_fell_after |= sf & served
            if not is_train:
                shuttle_half = ((shuttle.data.root_pos_w[:, 0] - u.scene.env_origins[:, 0]) >= net_x).long()
                serve_crossed |= live & served & (shuttle_half == 1 - server)
                return_crossed |= live & recv_seen & (shuttle_half == server)
                n_hits += (u.just_hit.sum(dim=1) * live).long()

        ids = done.nonzero(as_tuple=False).flatten()
        if ids.numel():
            S["rallies"] += ids.numel()
            S["robot_rallies"] += 2 * ids.numel()
            S["served"] += int(served[ids].sum())
            S["received"] += int(recv_seen[ids].sum())
            S["fall_any_robot_rally"] += int(fell_any[ids].sum())
            S["server_fell_before_serve"] += int(server_fell_before[ids].sum())
            S["server_fell_after_serve"] += int(server_fell_after[ids].sum())
            S["receiver_fell"] += int(fell_any[ids, 1 - server[ids]].sum())
            h = serve_height[ids]
            h = h[~torch.isnan(h)]
            S["serve_over_1_15"] += int((h > 1.15).sum())
            serve_heights += h.tolist()
            rally_steps += steps_in_rally[ids].tolist()
            if not is_train:
                win = info["rally_winner"].to(dev).long()[ids]
                srv = server[ids]
                was_served = served[ids]
                S["serve_crossed"] += int(serve_crossed[ids].sum())
                S["return_crossed"] += int(return_crossed[ids].sum())
                S["receiver_won"] += int((was_served & (win == 1 - srv)).sum())
                S["server_won"] += int((was_served & (win == srv)).sum())
                S["p0_won"] += int((win == 0).sum())
                S["p1_won"] += int((win == 1).sum())
                S["hits"] += int(n_hits[ids].sum())
                S["rally_3plus_hits"] += int((n_hits[ids] >= 3).sum())
            # start bookkeeping for the new rally
            serve_crossed[ids] = False
            return_crossed[ids] = False
            n_hits[ids] = 0
            server[ids] = server_now()[ids]
            served[ids] = False
            recv_seen[ids] = False
            fell_any[ids] = False
            server_fell_before[ids] = False
            server_fell_after[ids] = False
            serve_height[ids] = float("nan")
            steps_in_rally[ids] = 0

    def pct(a, b):
        return round(100.0 * a / b, 1) if b else None

    sh = torch.tensor(serve_heights) if serve_heights else torch.tensor([float("nan")])
    res = {
        "task": args_cli.task,
        "sim_dt": u.cfg.sim.dt,
        "decimation": u.cfg.decimation,
        "rallies": S["rallies"],
        "mean_rally_s": round(sum(rally_steps) / max(len(rally_steps), 1) * u.step_dt, 2),
        "serve_rate_%": pct(S["served"], S["rallies"]),
        "receive_rate_given_serve_%": pct(S["received"], S["served"]),
        "robot_fall_rate_per_rally_%": pct(S["fall_any_robot_rally"], S["robot_rallies"]),
        "server_fell_before_serve_%": pct(S["server_fell_before_serve"], S["rallies"]),
        "server_fell_after_serve_%": pct(S["server_fell_after_serve"], S["served"]),
        "receiver_fell_%": pct(S["receiver_fell"], S["rallies"]),
        "serve_height_median_m": round(float(sh.nanmedian()), 3),
        "serve_over_1.15m_%": pct(S["serve_over_1_15"], S["served"]),
        "timeouts": S["timeouts"],
    }
    if not is_train:
        # Real returns: "receive_rate" above only means the receiver's racket touched the shuttle.
        res.update({
            "serve_over_net_%": pct(S["serve_crossed"], S["served"]),
            "return_over_net_%": pct(S["return_crossed"], S["served"]),
            "receiver_won_%": pct(S["receiver_won"], S["served"]),
            "server_won_%": pct(S["server_won"], S["served"]),
            "rally_3plus_hits_%": pct(S["rally_3plus_hits"], S["served"]),
            "mean_hits_per_rally": round(S["hits"] / S["rallies"], 2) if S["rallies"] else None,
            "player_0_won": S["p0_won"],
            "player_1_won": S["p1_won"],
        })
    print("[CMP-RESULT] " + json.dumps(res, ensure_ascii=False), flush=True)
    if args_cli.out:
        with open(args_cli.out, "w") as f:
            json.dump(res, f, indent=2, ensure_ascii=False)
    env.close()


if __name__ == "__main__":
    try:
        main()
    finally:
        simulation_app.close()
