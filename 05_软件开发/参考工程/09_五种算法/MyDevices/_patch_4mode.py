# -*- coding: utf-8 -*-
import io, shutil, re

# ================= CONTROL.h =================
P='CONTROL.h'
shutil.copy(P,P+'.bak_4mode')
s=io.open(P,'r',encoding='gbk').read()

old_h=u"""/*---------------- Type3补偿网络参数（A/B两套独立参数，分别对应两种Type3模式，上板切换对比） ----------------*/
/* A套：CONTROL_MODE_TYPE3 —— MATLAB离线算好的差分系数，直接写死
   设计：板子实际 L=22uH/C=364uF, Fc=5kHz, 零329/658Hz 极点37.98k/50kHz
   对应模拟参数 R1=7199.7 R2=2096.5 R3=127 C1=1.5183n C2=230.67n C3=33n, GA=1.1484
   由 type3_100k_verify.m 的 c2d(...,'tustin') 在 Ts=40us(25kHz环)下算出 */
#define CTRL_T3_K1            (-2.451178f)  //X(n)
#define CTRL_T3_K2            ( 1.881981f)  //X(n-1)
#define CTRL_T3_K3            ( 2.421432f)  //X(n-2)
#define CTRL_T3_K4            (-1.911727f)  //X(n-3)
#define CTRL_T3_K5            (-0.380480f)  //Y(n-1)
#define CTRL_T3_K6            ( 0.905396f)  //Y(n-2)
#define CTRL_T3_K7            ( 0.475084f)  //Y(n-3)

/* B套：CONTROL_MODE_TYPE3_RC —— 单片机运行时按这组R/C现算系数(Tustin)
   默认与A套同一设计(板子22uH/364uF)，切模式可验证"MCU现算=MATLAB离线"
   想对比理论设计就换成33uH方案: R2=1900.7 C1=1.6747e-9 C2=254.42e-9 GA=1.1553
   (R1/R3/C3不变) */
#define CTRL_T3B_R1            7199.7
#define CTRL_T3B_R2            2096.5    //=2*pi*Fc*L*C*Vosc/(Vin*C3), 板子22uH/364uF
#define CTRL_T3B_R3            127.0
#define CTRL_T3B_C1            1.5183e-9
#define CTRL_T3B_C2            230.67e-9
#define CTRL_T3B_C3            33e-9
#define CTRL_T3B_GAIN_ADJ      1.1484    //开环在Fc=5kHz处归一|OL|=1

#define CTRL_T3_TS             40.0e-6   //控制环周期(隔周期计算=25kHz=40us)，两套共用；
                                         //离散化按真实环路周期现算，不必用文档里的10us"""

new_h=u"""/*---------------- Type3四种算法参数（OLED/串口切换对比） ----------------
   共同设计: Fc=5kHz, 零点329/658Hz, 极点37.98k/50kHz, Ts=40us(25kHz环)
   Type3-33 / Type3-22    : MATLAB c2d离线算好的差分系数，直接写死
   Type3-33RC / Type3-22RC: 单片机运行时按R/C参数Tustin现算(与MATLAB逐位等价) */

/* Type3-33：MATLAB离线系数，理论设计 L=33uH/C=220uF, GA=1.1553 */
#define CTRL_T3_33_K1         (-2.208881f)  //X(n)
#define CTRL_T3_33_K2         ( 1.695949f)  //X(n-1)
#define CTRL_T3_33_K3         ( 2.182075f)  //X(n-2)
#define CTRL_T3_33_K4         (-1.722754f)  //X(n-3)
#define CTRL_T3_33_K5         (-0.380480f)  //Y(n-1)
#define CTRL_T3_33_K6         ( 0.905396f)  //Y(n-2)
#define CTRL_T3_33_K7         ( 0.475084f)  //Y(n-3)

/* Type3-22：MATLAB离线系数，实际板子 L=22uH/C=364uF, GA=1.1484 */
#define CTRL_T3_22_K1         (-2.451178f)
#define CTRL_T3_22_K2         ( 1.881981f)
#define CTRL_T3_22_K3         ( 2.421432f)
#define CTRL_T3_22_K4         (-1.911727f)
#define CTRL_T3_22_K5         (-0.380480f)
#define CTRL_T3_22_K6         ( 0.905396f)
#define CTRL_T3_22_K7         ( 0.475084f)

/* Type3-33RC：MCU现算用R/C，理论 33uH/220uF (R2=2*pi*Fc*L*C*Vosc/(Vin*C3)) */
#define CTRL_T3RC_33_R1        7199.7
#define CTRL_T3RC_33_R2        1900.7
#define CTRL_T3RC_33_R3        127.0
#define CTRL_T3RC_33_C1        1.6747e-9
#define CTRL_T3RC_33_C2        254.42e-9
#define CTRL_T3RC_33_C3        33e-9
#define CTRL_T3RC_33_GAIN_ADJ  1.1553    //开环在Fc=5kHz处归一|OL|=1

/* Type3-22RC：MCU现算用R/C，实际板子 22uH/364uF */
#define CTRL_T3RC_22_R1        7199.7
#define CTRL_T3RC_22_R2        2096.5
#define CTRL_T3RC_22_R3        127.0
#define CTRL_T3RC_22_C1        1.5183e-9
#define CTRL_T3RC_22_C2        230.67e-9
#define CTRL_T3RC_22_C3        33e-9
#define CTRL_T3RC_22_GAIN_ADJ  1.1484

#define CTRL_T3_TS             40.0e-6   //控制环周期(隔周期计算=25kHz=40us)，四种共用；
                                         //离散化按真实环路周期现算，不必用文档里的10us"""

assert old_h in s, "h block"
s=s.replace(old_h,new_h)

old_h2=u"""	CONTROL_MODE_PID = 0,   //增量式PID（系数已按Ts=20us换算）
	CONTROL_MODE_TYPE3,     //Type3补偿器：MATLAB离线系数写死(CTRL_T3_K1~K7)
	CONTROL_MODE_TYPE3_RC   //Type3补偿器：MCU按CTRL_T3B_R/C运行时现算系数"""
new_h2=u"""	CONTROL_MODE_PID = 0,   //增量式PID（系数已按Ts=20us换算）
	CONTROL_MODE_TYPE3_33,  //Type3：MATLAB离线系数写死(33uH/220uF理论设计)
	CONTROL_MODE_TYPE3_22,  //Type3：MATLAB离线系数写死(22uH/364uF实际板子)
	CONTROL_MODE_TYPE3_33RC,//Type3RC：MCU按R/C现算(33uH理论设计)
	CONTROL_MODE_TYPE3_22RC //Type3RC：MCU按R/C现算(22uH实际板子)"""
assert old_h2 in s, "h enum"
s=s.replace(old_h2,new_h2)

m=re.search(r"void type_3_tustin\(void\);[^\n]*", s); assert m, "h decl"
s=s.replace(m.group(0), u"void type_3_tustin(CONTROL_Mode mode);                     //按33RC/22RC选R/C现算Type3系数")

io.open(P,'w',encoding='gbk',newline='').write(s)
print("CONTROL.h ok")

# ================= CONTROL.c =================
P='CONTROL.c'
shutil.copy(P,P+'.bak_4mode')
s=io.open(P,'r',encoding='gbk').read()

old_c1=u"""/* 由B套模拟Type3网络的R/C参数用Tustin双线性变换重算k1~k7（CONTROL_MODE_TYPE3_RC用）
   与MATLAB c2d(...,'tustin')逐位等价，已数值验证 */
void type_3_tustin(void)
{
	double R1,R2,R3,C1,C2,C3,Ts;
	double a1,a2,a3,a4,a5,k0,b1,b2,b3,b4,b5;
	double Gain_adj;

	R1=CTRL_T3B_R1;  C1=CTRL_T3B_C1;
	R2=CTRL_T3B_R2;  C2=CTRL_T3B_C2;
	R3=CTRL_T3B_R3;  C3=CTRL_T3B_C3;
	Gain_adj=CTRL_T3B_GAIN_ADJ;

	Ts=CTRL_T3_TS;             //采样周期，必须等于环路周期(25kHz=40us)"""
new_c1=u"""/* 由模拟Type3网络的R/C参数用Tustin双线性变换重算k1~k7（33RC/22RC两种模式用）
   mode=CONTROL_MODE_TYPE3_33RC -> 理论33uH/220uF设计参数
   mode=CONTROL_MODE_TYPE3_22RC -> 实际板子22uH/364uF设计参数
   与MATLAB c2d(...,'tustin')逐位等价，已数值验证 */
void type_3_tustin(CONTROL_Mode mode)
{
	double R1,R2,R3,C1,C2,C3,Ts;
	double a1,a2,a3,a4,a5,k0,b1,b2,b3,b4,b5;
	double Gain_adj;

	if(mode==CONTROL_MODE_TYPE3_33RC)  //33uH理论设计
	{
		R1=CTRL_T3RC_33_R1;  C1=CTRL_T3RC_33_C1;
		R2=CTRL_T3RC_33_R2;  C2=CTRL_T3RC_33_C2;
		R3=CTRL_T3RC_33_R3;  C3=CTRL_T3RC_33_C3;
		Gain_adj=CTRL_T3RC_33_GAIN_ADJ;
	}
	else                               //22uH实际板子
	{
		R1=CTRL_T3RC_22_R1;  C1=CTRL_T3RC_22_C1;
		R2=CTRL_T3RC_22_R2;  C2=CTRL_T3RC_22_C2;
		R3=CTRL_T3RC_22_R3;  C3=CTRL_T3RC_22_C3;
		Gain_adj=CTRL_T3RC_22_GAIN_ADJ;
	}

	Ts=CTRL_T3_TS;             //采样周期，必须等于环路周期(25kHz=40us)"""
assert old_c1 in s, "c tustin"
s=s.replace(old_c1,new_c1)

old_c2=u"""	if(g_mode==CONTROL_MODE_PID) { PID_INT(); return; }
	type_3_int();
	if(g_mode==CONTROL_MODE_TYPE3)        //A套：MATLAB离线系数直接写死
	{
		k1=CTRL_T3_K1; k2=CTRL_T3_K2; k3=CTRL_T3_K3; k4=CTRL_T3_K4;
		k5=CTRL_T3_K5; k6=CTRL_T3_K6; k7=CTRL_T3_K7;
	}
	else                                  //B套：MCU按R/C现算
		type_3_tustin();"""
new_c2=u"""	if(g_mode==CONTROL_MODE_PID) { PID_INT(); return; }
	type_3_int();
	if(g_mode==CONTROL_MODE_TYPE3_33)         //MATLAB离线系数(33uH理论)
	{
		k1=CTRL_T3_33_K1; k2=CTRL_T3_33_K2; k3=CTRL_T3_33_K3; k4=CTRL_T3_33_K4;
		k5=CTRL_T3_33_K5; k6=CTRL_T3_33_K6; k7=CTRL_T3_33_K7;
	}
	else if(g_mode==CONTROL_MODE_TYPE3_22)    //MATLAB离线系数(22uH板子)
	{
		k1=CTRL_T3_22_K1; k2=CTRL_T3_22_K2; k3=CTRL_T3_22_K3; k4=CTRL_T3_22_K4;
		k5=CTRL_T3_22_K5; k6=CTRL_T3_22_K6; k7=CTRL_T3_22_K7;
	}
	else                                      //33RC/22RC：MCU按R/C现算
		type_3_tustin(g_mode);"""
assert old_c2 in s, "c reset"
s=s.replace(old_c2,new_c2)

old_c3=u"type_3_cal((uint16_t)vout_mv,(uint16_t)g_ramp_mv);   //TYPE3/TYPE3_RC共用差分方程"
new_c3=u"type_3_cal((uint16_t)vout_mv,(uint16_t)g_ramp_mv);   //四种Type3模式共用差分方程"
assert old_c3 in s, "c isr comment"
s=s.replace(old_c3,new_c3)

io.open(P,'w',encoding='gbk',newline='').write(s)
print("CONTROL.c ok")

# ================= UI.c =================
P='UI.c'
shutil.copy(P,P+'.bak_4mode')
s=io.open(P,'r',encoding='gbk').read()

old_u1=u"""/* 算法名：索引对应CONTROL_Mode枚举 */
static const char * const mode_name[3] = { "PID", "TYPE3", "T3_RC" };

static void UI_DrawMode(void)
{
	CONTROL_Mode m = CONTROL_GetMode();
	if (m == CONTROL_MODE_TYPE3)         OLED_ShowString(36, 1, "TY3");
	else if (m == CONTROL_MODE_TYPE3_RC) OLED_ShowString(36, 1, "T3R");
	else                                 OLED_ShowString(36, 1, "PID");
}"""
new_u1=u"""/* 算法名：索引对应CONTROL_Mode枚举 */
static const char * const mode_name[5] = { "PID", "Type3-33", "Type3-22", "Type3-33RC", "Type3-22RC" };

static void UI_DrawMode(void)
{
	OLED_ShowString(30, 1, (char*)mode_name[CONTROL_GetMode()]);  //最长10字符,占x30~90
}"""
assert old_u1 in s, "u mode"
s=s.replace(old_u1,new_u1)

old_u2=u"""	if      (st == 2) OLED_ShowString(72, 1, "FLT");
	else if (st == 1) OLED_ShowString(72, 1, "RUN");
	else              OLED_ShowString(72, 1, "OFF");"""
new_u2=u"""	if      (st == 2) OLED_ShowString(104, 1, "FLT");
	else if (st == 1) OLED_ShowString(104, 1, "RUN");
	else              OLED_ShowString(104, 1, "OFF");"""
assert old_u2 in s, "u state"
s=s.replace(old_u2,new_u2)

old_u3=u"CONTROL_SetMode((CONTROL_Mode)((CONTROL_GetMode() + 1) % 3));  //PID->TYPE3->T3_RC循环"
new_u3=u"CONTROL_SetMode((CONTROL_Mode)((CONTROL_GetMode() + 1) % 5));  //PID->T3-33->T3-22->T3-33RC->T3-22RC循环"
assert old_u3 in s, "u cycle"
s=s.replace(old_u3,new_u3)

io.open(P,'w',encoding='gbk',newline='').write(s)
print("UI.c ok")

# ================= main.c =================
P='../Core/Src/main.c'
shutil.copy(P,P+'.bak_4mode')
s=io.open(P,'r',encoding='gbk').read()
old_m="CONTROL_Init(CONTROL_MODE_TYPE3);"
new_m="CONTROL_Init(CONTROL_MODE_TYPE3_22);"
assert old_m in s, "main"
s=s.replace(old_m,new_m)
io.open(P,'w',encoding='gbk',newline='').write(s)
print("main.c ok")
