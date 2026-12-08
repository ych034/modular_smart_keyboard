function [uq, state, tau_cmd] = haptic_controller_step(state, theta_raw, mode, cfg, p)
% haptic_controller_step  Single 10 kHz FOC haptic control tick.
%
% Modes:
%   1 - Precision detents
%   2 - Hard end-stops (0 to 270 deg)
%   3 - Viscous damping
%   4 - Spring return-to-center
%   5 - Virtual flywheel (partial friction comp + light ticks)

%% Alpha-beta observer for smooth velocity from quantized encoder counts
theta_pred = state.theta_hat + state.omega_hat * p.Ts;
err = theta_raw - theta_pred;
state.theta_hat = theta_pred + p.a_ab * err;
state.omega_hat = state.omega_hat + (p.b_ab / p.Ts) * err;

th = state.theta_hat;
om = state.omega_hat;

%% Force field synthesis
switch mode
    case 1  % Detents
        tau_cmd = -cfg.detent_torque * sin(cfg.detent_count * th) - cfg.detent_kd * om;

    case 2  % Unilateral end-stops: clamp push-out force so damping never feels "sticky" on exit
        if th < cfg.stop_min
            tau_cmd = max(0, cfg.wall_kp * (cfg.stop_min - th) - cfg.wall_kd * om);
        elseif th > cfg.stop_max
            tau_cmd = min(0, cfg.wall_kp * (cfg.stop_max - th) - cfg.wall_kd * om);
        else
            tau_cmd = -cfg.in_zone_kd * om;
        end

    case 3  % Viscous drag
        tau_cmd = -cfg.viscous_kd * om;

    case 4  % Spring return
        tau_cmd = cfg.spring_kp * (cfg.spring_target - th) - cfg.spring_kd * om;

    case 5  % Flywheel: cap friction assist below B_mech to guarantee passivity
        b_assist = min(cfg.fly_assist_b, 0.9 * p.B_mech);
        tau_cmd = b_assist * om - cfg.fly_tick_torque * sin(cfg.fly_tick_count * th);

    otherwise
        tau_cmd = 0;
end

%% Current clamp + back-EMF feedforward + SVPWM voltage limit
iq_cmd = max(-p.I_peak_drv, min(p.I_peak_drv, tau_cmd / p.Kt));
uq_cmd = iq_cmd * p.Rs_eff + p.Ke * om;
uq = max(-p.U_max, min(p.U_max, uq_cmd));
end
