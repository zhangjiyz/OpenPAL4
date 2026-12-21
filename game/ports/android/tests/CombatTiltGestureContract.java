package org.pal4.port;

public final class CombatTiltGestureContract {
    private final CombatTiltGesture g = new CombatTiltGesture();
    private long time = 1_000_000_000L;

    private void expect(int actual, int expected) {
        if (actual != expected) throw new AssertionError("expected " + expected + ", got " + actual);
    }
    private int sample(double degrees, int sign) {
        double a = Math.toRadians(degrees) / 2;
        return g.rotation(time += 20_000_000L, 0, 0, (float)Math.sin(a)*sign, (float)Math.cos(a)*sign);
    }
    private void run() {
        for (int home : new int[]{0, 90, -90, 173}) {
            g.reset();
            expect(sample(home, 1), 0);
            expect(sample(home+10, 1), 0);
            expect(sample(home+14, -1), -1);
            for(int i=0;i<60;i++)expect(sample(home+16, 1), 0);
            expect(sample(home+6, 1), 0);
            expect(sample(home+13, 1), 0);
            expect(sample(home+3, 1), 0);
            expect(sample(home-15, 1), 1);
            expect(sample(home, 1), 0);
            expect(sample(home-15, 1), 0); // debounce
            time += 500_000_000L;
            expect(sample(home+22, 1), 0); // pause: new neutral pose
            expect(sample(home+22, 1), 0);
        }
        g.reset();
        expect(sample(0, 1), 0);
        expect(g.rotation(time+=20_000_000L, .5f,0,0,.8660254f),0); // pitch
        expect(g.rotation(time+=20_000_000L, 0,.5f,0,.8660254f),0);
        expect(g.rotation(time+=20_000_000L, 0,0,Float.NaN,0),0);
        expect(g.rotation(time-20_000_100L, 0,0,.5f,.8660254f),0);
        g.reset();
        for(int i=0;i<100;i++)expect(g.gyro(time+=20_000_000L,.02f),0);
        expect(g.gyro(time+=100_000_000L,2.5f),-1);
        for(int i=0;i<30;i++)expect(g.gyro(time+=20_000_000L,0),0);
        expect(g.gyro(time+=100_000_000L,-2.5f),0);
        expect(g.gyro(time+=100_000_000L,-2.5f),1);
        expect(g.gyro(time+=500_000_000L,5),0);
        System.out.println("Combat tilt gesture: rotation vector and gyro passed");
    }
    public static void main(String[] args) { new CombatTiltGestureContract().run(); }
}
