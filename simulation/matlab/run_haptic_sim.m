function out = run_haptic_sim(show_plots)
% run_haptic_sim  Closed-loop verification of the 5 haptic modes, bus voltage
%                 margins (3.7V / 4.8V / 8.0V), and damping stability limits.
%
% Usage:
%   out = run_haptic_sim();       % Runs checks and plots figures
%   out = run_haptic_sim(false);  % Headless batch mode

if nargin < 1 || isempty(show_plots)
    show_plots = true;
end

cfg = make_default_cfg();

%% 1. All 5 haptic modes at nominal 4.8V USB bus
p_nom = foc_plant_params(4.8, 'nom');
mode_names = { ...
    'Mode 1: Detents (24)', ...
    'Mode 2: End-Stop (0-270)', ...
    'Mode 3: Viscous Damping', ...
    'Mode 4: Spring Return', ...
    'Mode 5: Flywheel'};

fprintf('\n=== Module A (4.8V USB, Nominal GM2804) - Haptic Modes ===\n');
fprintf('%-25s | %8s | %8s | %10s | %9s | %s\n', ...
    'Haptic Mode', 'Peak Iq', 'RMS Iq', 'Idle Buzz', 'Saturated', 'Metric');
fprintf('%s\n', repmat('-', 1, 92));

if show_plots
    fig1 = figure('Name', '5 Haptic Modes - Angle & Velocity (4.8V)', 'Position', [50 100 1350 620]);
    fig2 = figure('Name', '5 Haptic Modes - Voltage & Current (4.8V)', 'Position', [80 60 1350 620]);
end

modes_out = repmat(struct('res', [], 'metrics', []), 1, 5);
for m = 1:5
    res = simulate_mode(m, p_nom, cfg, 0.8);
    met = analyze_metrics(m, res, p_nom, cfg);
    modes_out(m).res = res;
    modes_out(m).metrics = met;

    sat_str = 'No';
    if met.is_saturated, sat_str = 'Yes(Clip)'; end
    buzz_str = 'Clean';
    if met.is_buzzing, buzz_str = 'WARN:Buzz'; end

    fprintf('%-25s | %6.2f A | %6.2f A | %7.1f mA | %-9s | %s [%s]\n', ...
        mode_names{m}, met.peak_iq, met.rms_iq, met.idle_buzz_ma, sat_str, met.note, buzz_str);

    if show_plots
        figure(fig1);
        subplot(2, 5, m);
        plot(res.t, res.theta * 180/pi, 'LineWidth', 1.6);
        title(mode_names{m}); ylabel('Angle (deg)'); grid on;
        if m == 2
            hold on; plot([0 res.t(end)], [270 270], '--r', 'LineWidth', 1.1);
        end

        subplot(2, 5, m + 5);
        plot(res.t, res.omega, 'LineWidth', 1.5, 'Color', [0.85 0.33 0.10]);
        ylabel('Omega (rad/s)'); xlabel('Time (s)'); grid on;

        figure(fig2);
        subplot(2, 5, m);
        plot(res.t, res.uq, 'LineWidth', 1.4); hold on;
        plot([0 res.t(end)], [ p_nom.U_max  p_nom.U_max], '--r', 'LineWidth', 1.0);
        plot([0 res.t(end)], [-p_nom.U_max -p_nom.U_max], '--r', 'LineWidth', 1.0);
        title(mode_names{m}); ylabel('u_q (V)');
        ylim([-p_nom.U_max * 1.2, p_nom.U_max * 1.2]); grid on;

        subplot(2, 5, m + 5);
        plot(res.t, res.iq, 'LineWidth', 1.4, 'Color', [0.47 0.67 0.19]); hold on;
        plot([0 res.t(end)], [ p_nom.I_rms_thermal  p_nom.I_rms_thermal], '--r', 'LineWidth', 1.0);
        plot([0 res.t(end)], [-p_nom.I_rms_thermal -p_nom.I_rms_thermal], '--r', 'LineWidth', 1.0);
        ylabel('i_q (A)'); xlabel('Time (s)'); grid on;
    end
end

%% 2. Bus voltage sweep & motor resistance sensitivity
fprintf('\n=== Bus Voltage & GM2804 Winding Sensitivity ===\n');
fprintf('%-8s | %-15s | %15s | %19s | %10s\n', ...
    'V_bus', 'Motor Variant', 'Max Hold Torque', '25mNm Wall Penet.', 'Peak Iq');
fprintf('%s\n', repmat('-', 1, 82));

v_list   = [3.7, 4.8, 8.0];
var_list = {'low_r', 'nom', 'high_r'};
var_lbl  = {'Low-R (2.75 Ohm)', 'Nom (3.50 Ohm)', 'High-R (4.50 Ohm)'};
v_colors = {[0.85 0.33 0.10], [0.00 0.45 0.74], [0.47 0.67 0.19]};

if show_plots
    figure('Name', 'Rail Comparison & Kd Stability Scan', 'Position', [120 120 1150 480]);
    subplot(1, 2, 1); hold on;
end

rail_sweep = repmat(struct('v_bus', 0, 'variant', '', 'max_hold_mnm', 0, 'pen_deg', 0, 'peak_iq', 0), 3, 3);
for vi = 1:numel(v_list)
    for vj = 1:numel(var_list)
        pv = foc_plant_params(v_list(vi), var_list{vj});
        max_hold_mnm = pv.Kt * min(pv.U_max / pv.Rs_eff, pv.I_peak_drv) * 1000;
        res_wall = simulate_mode(2, pv, cfg, 0.8);
        pen_deg  = max(res_wall.theta * 180/pi) - 270;
        pk_iq    = max(abs(res_wall.iq));

        rail_sweep(vi, vj).v_bus        = v_list(vi);
        rail_sweep(vi, vj).variant      = var_list{vj};
        rail_sweep(vi, vj).max_hold_mnm = max_hold_mnm;
        rail_sweep(vi, vj).pen_deg      = pen_deg;
        rail_sweep(vi, vj).peak_iq      = pk_iq;

        fprintf('%5.1f V  | %-15s | %10.1f mNm  | %14.1f deg  | %7.2f A\n', ...
            v_list(vi), var_lbl{vj}, max_hold_mnm, pen_deg, pk_iq);

        if show_plots && vj == 2
            plot(res_wall.t, res_wall.theta * 180/pi, 'LineWidth', 1.8, 'Color', v_colors{vi});
        end
    end
end

if show_plots
    plot([0 0.8], [270 270], '--k', 'LineWidth', 1.2);
    title('Mode 2 End-Stop Impact (25 mNm into 270 deg wall)');
    xlabel('Time (s)'); ylabel('Angle (deg)');
    legend('3.7 V (Low Batt)', '4.8 V (USB Wired)', '8.0 V (Boost)', '270 deg Wall', 'Location', 'best');
    grid on;
end

%% 3. Viscous damping Kd noise-amplification scan
kd_scan  = [0.003, 0.006, 0.010, 0.014, 0.018, 0.022, 0.026];
buzz_kd  = zeros(size(kd_scan));
cfg_scan = cfg;
buzz_thresh_ma = 50;

fprintf('\n=== Viscous Damping Kd Stability Scan @ 4.8V (100 Hz Observer) ===\n');
for i = 1:numel(kd_scan)
    cfg_scan.viscous_kd = kd_scan(i);
    % Simulate 0.8 s so hand torque ends at 0.45 s and velocity settles before t >= 0.55 s
    res_s = simulate_mode(3, p_nom, cfg_scan, 0.8);
    idle_mask = res_s.t >= 0.55;
    buzz_kd(i) = sqrt(mean(res_s.iq(idle_mask).^2)) * 1000;

    flag = 'SAFE';
    if buzz_kd(i) > buzz_thresh_ma, flag = 'BUZZ / UNSTABLE'; end
    fprintf('  Kd = %.3f N*m/(rad/s) -> Idle Noise RMS = %6.1f mA [%s]\n', ...
        kd_scan(i), buzz_kd(i), flag);
end

if show_plots
    subplot(1, 2, 2);
    semilogy(kd_scan, buzz_kd, '-o', 'LineWidth', 1.8); hold on;
    plot([kd_scan(1) kd_scan(end)], [buzz_thresh_ma buzz_thresh_ma], '--r', 'LineWidth', 1.2);
    title('Mode 3 Viscous Damping Kd Stability Boundary');
    xlabel('Damping Kd [N*m/(rad/s)]'); ylabel('Idle Noise Iq RMS (mA)');
    legend('Simulated Idle Iq RMS', '50 mA Buzz Threshold', 'Location', 'best');
    grid on;
end

%% 4. Summary derived from simulated data
safe_idx = find(buzz_kd <= buzz_thresh_ma);
if isempty(safe_idx)
    max_safe_kd = 0;
else
    max_safe_kd = kd_scan(safe_idx(end));
end

fprintf('\n=== Simulation Summary ===\n');
fprintf('  Nominal hold torque (3.7V / 4.8V / 8.0V): %.1f / %.1f / %.1f mNm (worst-case High-R @ 3.7V: %.1f mNm)\n', ...
    rail_sweep(1, 2).max_hold_mnm, rail_sweep(2, 2).max_hold_mnm, rail_sweep(3, 2).max_hold_mnm, rail_sweep(1, 3).max_hold_mnm);
fprintf('  25 mNm end-stop penetration (nom): 3.7V = %.1f deg, 4.8V = %.1f deg, 8.0V = %.1f deg\n', ...
    rail_sweep(1, 2).pen_deg, rail_sweep(2, 2).pen_deg, rail_sweep(3, 2).pen_deg);
fprintf('  Max viscous Kd under %.0f mA idle buzz limit (100 Hz AB observer): %.3f N*m/(rad/s)\n', ...
    buzz_thresh_ma, max_safe_kd);

out.cfg        = cfg;
out.p_nom      = p_nom;
out.modes      = modes_out;
out.rail_sweep = rail_sweep;
out.kd_scan    = struct('kd', kd_scan, 'idle_buzz_ma', buzz_kd, 'max_safe_kd', max_safe_kd);
end

%% Local helpers
function cfg = make_default_cfg()
cfg.detent_count    = 24;
cfg.detent_torque   = 0.015;            % [N*m]
cfg.detent_kd       = 0.0022;           % [N*m/(rad/s)]
cfg.stop_min        = 0;                % [rad]
cfg.stop_max        = 270 * pi / 180;   % [rad]
cfg.wall_kp         = 0.45;             % [N*m/rad]
cfg.wall_kd         = 0.0065;           % [N*m/(rad/s)]
cfg.in_zone_kd      = 0.0002;
cfg.viscous_kd      = 0.012;            % [N*m/(rad/s)]
cfg.spring_target   = 0;                % [rad]
cfg.spring_kp       = 0.08;             % [N*m/rad]
cfg.spring_kd       = 0.0028;           % [N*m/(rad/s)]
cfg.fly_assist_b    = 0.00001;          % 50% of B_mech for safe free-spin assist
cfg.fly_tick_torque = 0.0018;           % [N*m]
cfg.fly_tick_count  = 24;
end

function res = simulate_mode(mode, p, cfg, T_total)
dt     = p.Ts;
n_sub  = 10;                    % 10 us sub-steps to resolve Ls/Rs_eff (~0.27 ms) RL dynamics
dt_sub = dt / n_sub;
N      = round(T_total / dt);
t      = (0 : N-1) * dt;
rng(1);                         % Fixed seed so voltage/variant sweeps see identical encoder noise

theta = zeros(1, N);
omega = zeros(1, N);
iq    = zeros(1, N);
uq    = zeros(1, N);
state = struct('theta_hat', 0, 'omega_hat', 0);

if mode == 2
    % Start near the upper boundary so the twist tests the 270 deg stop
    theta(1) = 250 * pi / 180;
    state.theta_hat = theta(1);
end

for k = 1 : N-1
    tau_hand = hand_torque_profile(mode, t(k));

    % Quantized 14-bit encoder reading + Gaussian noise
    theta_raw = round((theta(k) + p.sigma_rad * randn) / p.d_theta) * p.d_theta;

    % Discrete 10 kHz controller update (ZOH voltage held over n_sub plant steps)
    [uq(k), state] = haptic_controller_step(state, theta_raw, mode, cfg, p);

    iq_curr = iq(k);
    om_curr = omega(k);
    th_curr = theta(k);
    for s = 1:n_sub
        di_dt    = (uq(k) - p.Rs_eff * iq_curr - p.Ke * om_curr) / p.Ls;
        iq_curr  = iq_curr + di_dt * dt_sub;
        tau_cog  = p.tau_cog_amp * sin(p.cog_order * th_curr);
        tau_coul = p.tau_coul * tanh(om_curr / 0.5);
        tau_net  = p.Kt * iq_curr + tau_hand - p.B_mech * om_curr - tau_coul - tau_cog;
        om_curr  = om_curr + (tau_net / p.J) * dt_sub;
        th_curr  = th_curr + om_curr * dt_sub;
    end

    iq(k+1)    = iq_curr;
    omega(k+1) = om_curr;
    theta(k+1) = th_curr;
end
uq(N) = uq(N-1);

res = struct('t', t, 'theta', theta, 'omega', omega, 'iq', iq, 'uq', uq);
end

function tau_hand = hand_torque_profile(mode, tk)
tau_hand = 0;
switch mode
    case 1
        if tk >= 0.05 && tk <= 0.25, tau_hand = 0.022; end
    case 2
        if tk >= 0.05 && tk <= 0.35, tau_hand = 0.025; end
    case 3
        if tk >= 0.05 && tk <= 0.45, tau_hand = 0.015; end
    case 4
        if tk >= 0.10 && tk <= 0.30, tau_hand = 0.015; end
    case 5
        if tk >= 0.05 && tk <= 0.15, tau_hand = 0.020; end
end
end

function met = analyze_metrics(mode, res, p, cfg)
met.peak_iq      = max(abs(res.iq));
met.rms_iq       = sqrt(mean(res.iq.^2));
met.is_saturated = max(abs(res.uq)) >= (p.U_max - 1e-3);

% Tail 25% of simulation checks static hold buzz (Mode 5 is still coasting by design)
tail_idx = round(0.75 * numel(res.iq)) : numel(res.iq);
met.idle_buzz_ma = sqrt(mean(res.iq(tail_idx).^2)) * 1000;
met.is_buzzing   = (mode ~= 5) && (met.idle_buzz_ma > 50);

th_deg = res.theta * 180 / pi;
switch mode
    case 1
        step_deg = 360 / cfg.detent_count;
        snapped  = round(th_deg(end) / step_deg) * step_deg;
        met.note = sprintf('Snapped %.0f deg (err %.2f deg)', snapped, abs(th_deg(end) - snapped));
    case 2
        pen_deg  = max(th_deg) - 270;
        met.note = sprintf('Max pen %.1f deg, rest %.1f deg', pen_deg, th_deg(end));
    case 3
        met.note = sprintf('Peak speed %.2f rad/s', max(res.omega));
    case 4
        rel_idx   = find(res.t >= 0.30);
        peak_deg  = max(max(th_deg(rel_idx)), 1e-6);
        overshoot = max(0, -min(th_deg(rel_idx)) / peak_deg * 100);
        idx_unset = find(abs(th_deg(rel_idx)) > 0.02 * peak_deg, 1, 'last');
        if isempty(idx_unset)
            t_settle = 0;
        else
            t_settle = res.t(rel_idx(idx_unset)) - 0.30;
        end
        met.note = sprintf('Overshoot %.1f%%, Ts %.3fs', overshoot, t_settle);
    case 5
        met.note = sprintf('Coasted %.1f revs', th_deg(end) / 360);
end
end
