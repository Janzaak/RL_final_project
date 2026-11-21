"""Export an RSL-RL checkpoint (model_*.pt) to a TorchScript policy for the play branch.

The exported module contains the fixed actor observation normalizer and the
deterministic actor MLP: forward(obs[N, 120]) -> actions[N, 23].
No Isaac Sim is needed:

    python scripts/rsl_rl/export_jit.py logs/rsl_rl/badmintonlab_game/<run>/model_XXXX.pt -o policy.pt
"""

import argparse
import os

import torch
from torch import nn

ACTIVATIONS = {"elu": nn.ELU, "relu": nn.ReLU, "tanh": nn.Tanh, "selu": nn.SELU, "lrelu": nn.LeakyReLU}


class JitPolicy(nn.Module):
    def __init__(self, sd: dict, activation: str, eps: float):
        super().__init__()
        idx = sorted({int(k.split(".")[1]) for k in sd if k.startswith("actor.") and k.endswith(".weight")})
        layers = []
        for i, j in enumerate(idx):
            w = sd[f"actor.{j}.weight"]
            lin = nn.Linear(w.shape[1], w.shape[0])
            lin.weight.data.copy_(w)
            lin.bias.data.copy_(sd[f"actor.{j}.bias"])
            layers.append(lin)
            if i < len(idx) - 1:
                layers.append(ACTIVATIONS[activation]())
        self.actor = nn.Sequential(*layers)
        obs_dim = layers[0].in_features
        if "actor_obs_normalizer._mean" in sd:
            mean = sd["actor_obs_normalizer._mean"].reshape(1, -1)
            std = sd["actor_obs_normalizer._std"].reshape(1, -1)
        else:
            mean, std, eps = torch.zeros(1, obs_dim), torch.ones(1, obs_dim), 0.0
        self.register_buffer("obs_mean", mean.float().clone())
        self.register_buffer("obs_denom", (std.float() + eps).clone())

    def forward(self, observations: torch.Tensor) -> torch.Tensor:
        x = (observations.float() - self.obs_mean) / self.obs_denom
        return self.actor(x)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("checkpoint")
    p.add_argument("-o", "--output", default=None, help="Default: <run_dir>/exported/policy_<iter>.pt")
    p.add_argument("--activation", default="elu")
    p.add_argument("--eps", type=float, default=1e-2, help="EmpiricalNormalization eps (rsl_rl default 1e-2).")
    a = p.parse_args()

    ckpt = torch.load(a.checkpoint, map_location="cpu", weights_only=False)
    sd = ckpt["model_state_dict"]
    policy = JitPolicy(sd, a.activation, a.eps).eval()
    scripted = torch.jit.script(policy)

    out = a.output
    if out is None:
        stem = os.path.splitext(os.path.basename(a.checkpoint))[0].replace("model_", "policy_")
        out = os.path.join(os.path.dirname(os.path.abspath(a.checkpoint)), "exported", stem + ".pt")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    torch.jit.save(scripted, out)

    # Sanity check: reload, varying batch sizes, finite outputs, matches eager.
    loaded = torch.jit.load(out)
    obs_dim = policy.actor[0].in_features
    for n in (1, 7, 64):
        x = torch.randn(n, obs_dim)
        y = loaded(x)
        assert y.shape == (n, policy.actor[-1].out_features) and torch.isfinite(y).all()
        assert torch.allclose(y, policy(x), atol=1e-6)
    print(f"[OK] iter={ckpt.get('iter')} obs_dim={obs_dim} act_dim={y.shape[1]} -> {out}")


if __name__ == "__main__":
    main()
