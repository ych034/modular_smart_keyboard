function p = foc_plant_params(v_bus, variant)
% foc_plant_params  Hardware, motor, and observer parameters for Module A dial.
%
% Inputs:
%   v_bus   - DC bus voltage [V], typically 3.7 (low batt), 4.8 (USB), or 8.0 (boost)
%   variant - GM2804 winding spread: 'nom', 'low_r', or 'high_r'

if nargin < 1 || isempty(v_bus),   v_bus   = 4.8;   end
if nargin < 2 || isempty(variant), variant = 'nom'; end

%% Control loop timing (STM32G431 @ 10 kHz)
p.fs = 10e3;            % FOC loop rate [Hz]
p.Ts = 1 / p.fs;        % Sample period [s]

%% Power stage limits (TMC6300-LA)
p.V_bus         = v_bus;
p.U_max         = v_bus / sqrt(3);  % Amplitude-invariant SVPWM linear ceiling [V]
p.R_mos         = 0.17;             % Driver half-bridge on-resistance [Ohm]
p.I_rms_thermal = 0.45;             % Continuous thermal current budget [A]
p.I_peak_drv    = 2.0;              % TMC6300 peak current limit [A]

%% Motor electrical & magnetic constants (GM2804 12N14P)
p.P = 7;                % Pole pairs

switch lower(variant)
    case 'low_r'
        p.Rs = 2.75;  p.Ls = 0.7e-3;  p.KV = 210;
    case 'high_r'
        p.Rs = 4.50;  p.Ls = 1.4e-3;  p.KV = 170;
    case 'nom'
        p.Rs = 3.50;  p.Ls = 1.0e-3;  p.KV = 190;
    otherwise
        error('foc_plant_params:UnknownVariant', ...
            'Unknown motor variant "%s". Expected ''nom'', ''low_r'', or ''high_r''.', variant);
end

p.Rs_eff = p.Rs + p.R_mos;                      % Total phase resistance seen by controller [Ohm]
p.psi_f  = 60 / (2 * pi * sqrt(3) * p.P * p.KV); % Flux linkage from line-to-line KV [Wb]
p.Kt     = 1.5 * p.P * p.psi_f;                 % Torque constant in amplitude-invariant dq [N*m/A]
p.Ke     = (2/3) * p.Kt;                        % Back-EMF constant (Uq = Ke * omega_m) [V/(rad/s)]

%% Mechanical load & non-idealities
p.J           = 2.5e-5;   % Rotor + machined knob inertia [kg*m^2]
p.B_mech      = 2.0e-5;   % Bearing viscous friction [N*m/(rad/s)]
p.tau_coul    = 0.8e-3;   % Coulomb sliding friction [N*m]
p.tau_cog_amp = 1.0e-3;   % Peak cogging torque [N*m]
p.cog_order   = 84;       % Cogging cycles per rev (LCM(12, 14) = 84)

%% 14-bit magnetic encoder (MT6701CT-STD)
p.enc_bits   = 14;
p.enc_counts = 2^p.enc_bits;
p.d_theta    = 2 * pi / p.enc_counts;   % 1 LSB step [rad]
p.sigma_lsb  = 1.2;                     % Measured noise std dev [LSB]
p.sigma_rad  = p.sigma_lsb * p.d_theta;

%% Alpha-beta tracking observer (100 Hz critically damped)
p.f_bw_ab = 100;                        % Observer bandwidth [Hz]
p.zeta_ab = 0.707;
wn        = 2 * pi * p.f_bw_ab;
p.a_ab    = 2 * p.zeta_ab * wn * p.Ts;  % Position correction gain (alpha)
p.b_ab    = (wn * p.Ts)^2;              % Velocity correction gain (beta)
end
