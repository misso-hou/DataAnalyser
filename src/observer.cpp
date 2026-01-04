#include "observer.h"

namespace drive{
namespace control{

using namespace rls_filter;
using namespace Eigen;

template <typename T, int N>
using VectorXt = Matrix<T, N, 1>;

//******需求一:纵向力观测器*******/
/**
 * step01->estimate brake gain(RLS)[RLS又需要用到纵向力去迭代估计]
 * step02->calculate brake torque(brake pressure*brake gain)
 * step03->observer estimate wheel force Fx
 * step04->estimate acceleration compensation factor(RLS) [补偿ebs控制器造成的加速度误差],适当降低任务难度,可以先辨识刹车性能下降
 */
//******需求二:横向观测器*******/

// REVIEW:

/**
 * @brief:initilize luenber observer(wheel longitudinal force observer)
 */
void BrakeTorqueObserver::initBrakeObserver(){
    //TODO:set vehicle params
    // model_params_.drag_coeff = raw_param_->drag_coefficient();
    // model_params_.front_area = raw_param_->vehicle_frontal_area();
    // model_params_.rolling_friction_coeff = raw_param_->rolling_friction_coefficient();
    // TEST
    model_params_.ts = 0.05;
    model_params_.wheel_inertia = 100.0;
    model_params_.wheel_radius = 0.6;
    model_params_.brake_gain = 0.6; 
    model_params_.drag_coeff = 0.68;       //aero drag 
    model_params_.front_area = 10.0;
    model_params_.rolling_friction_coeff = 0.007;
    model_params_.mass = 29000.0;
    //state space matrices
    mat_a_ = Eigen::MatrixXd::Zero(2,2);
    mat_b_ = Eigen::MatrixXd::Zero(2,1);
    mat_c_ = Eigen::MatrixXd::Zero(2,2);
    mat_a_(0,0) = 1.0;
    mat_a_(1,0) = -model_params_.wheel_radius * model_params_.ts/model_params_.wheel_inertia;
    mat_b_(1,0) = model_params_.ts/model_params_.wheel_inertia;
    mat_c_(1,1) = 1.0;
    L_ = Eigen::MatrixXd::Zero(2,1);
    L_(0,0) = -500;
    L_(1,0) = 1;
    x_hat_ = Eigen::MatrixXd::Zero(2,1);
    y_mes_ = Eigen::MatrixXd::Zero(2,1);
    brake_gain_RLS_ = std::make_unique<RLSFilter<double,1>>(1.0,1.0);
    Eigen::Matrix<double, 1, 1> w0;
    w0 << 120.0;
    brake_gain_RLS_->setEstimatedCoefficients(w0);
}


/**
 * @brief:propogate the state space model
 * wheel dynamic-> I*omege_w_dot - R*Fx + T_brake = 0
 * state->(Fx,omega_wheel,)
 */
void BrakeTorqueObserver::stateUpdate(const double& pressure,
                                      const double& acceleration,
                                      const double& wheel_speed){
    //step0->update measurement
    y_mes_(1,0) = wheel_speed;                                  
    //step1->update state space matrices(time invariant,ignore)
    mat_a_(0,0) = 1.0;
    mat_a_(1,0) = -model_params_.wheel_radius * model_params_.ts/model_params_.wheel_inertia;
    mat_b_(1,0) = model_params_.ts/model_params_.wheel_inertia;
    mat_c_(1,1) = 1.0;
    //step2->first order approximation of ODE                                    
    double brake_torque = brake_gain_ * pressure;
    auto y_error = y_mes_ - mat_c_ * x_hat_;
    x_hat_ += (mat_a_ * x_hat_ + mat_b_ * brake_torque) + L_ * y_error;
    tyre_road_force_ = x_hat_(0,0);
}

/**
 * @brief:calculate coasting force based on formula(aero drag,rolling resistence,gravity component)
 */
double BrakeTorqueObserver::computeCoastingForce(const double& v) {
    double aero_drag = ComputeAeroDrag(v);           
    double roll_resistance = ComputeRollingResis();   // REVIEW:
    // double F_grav = ComputeGravityLoad(vehicle_mass, pitch);
    // double F_total = - F_aero - F_roll - F_grav;
    double total_force = -aero_drag - roll_resistance;      //ignore insignificant external force
    // std::cout << "debug->aero drag:" << aero_drag << "; rolling resistence:" << roll_resistance << std::endl;
    return total_force;
}

double BrakeTorqueObserver::ComputeAeroDrag(double v) {
    return 0.5 * model_params_.drag_coeff * model_params_.front_area * AIR_DENSITY * v * v;
}

double BrakeTorqueObserver::ComputeRollingResis() {
    return model_params_.rolling_friction_coeff * model_params_.mass * GRAVITY_ACCELERATION;
}

/**
 * @brief:estimate brake gain(in brake state)
 * note:是否需要考虑缓速器的影响???
 */
double BrakeTorqueObserver::estimateBrakeGain(const double& v,
                                            const double& acc_mes, 
                                            const double& pressure){
    //calculate coasting force
    double coasting_force = computeCoastingForce(v);
    //calculate tyre-road contact force(longitudinal force - coasting force) 
    double virtual_brake_torque = (acc_mes * model_params_.mass + coasting_force) * model_params_.wheel_radius;
    //calculate measured/real brake gain
    if(fabs(pressure) > 50){
        // virtual_brake_gain = virtual_brake_torque / pressure;   //(brake_torque-wheel_inertia_torque)/pressure
        // std::cout << "debug->virtual_brake_torque:" << virtual_brake_torque << "; pressure:" << pressure<<  "; virtual_brake_gain:" << virtual_brake_gain << std::endl;
        Eigen::Matrix<double,1,1> new_x;
        new_x << pressure;
        brake_gain_RLS_->update(new_x,virtual_brake_torque);
        // auto updated_brake_gain = brake_gain_RLS_->estimatedCoefficients();                                                 
        // brake_gain_ = updated_brake_gain[0];   
        std::cout << "debug-> RLS brake gain:" << brake_gain_ << std::endl;
    }                 
    auto updated_brake_gain = brake_gain_RLS_->estimatedCoefficients();                                                 
    brake_gain_ = updated_brake_gain[0];   
    return brake_gain_;                                        
}

}
}
