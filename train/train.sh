export OMNI_KIT_ACCEPT_EULA=YES

export CUDA_VISIBLE_DEVICES=0,1,2,5,6,7

python -m torch.distributed.run --nnodes=1 --nproc_per_node=6 \
    scripts/rsl_rl/train.py --headless --distributed \
    --num_envs 8192 --max_iterations 2000 --num_mini_batches 32 \
    > train.log 2>&1