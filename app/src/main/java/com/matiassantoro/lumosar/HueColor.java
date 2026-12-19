package com.matiassantoro.lumosar;

/** Color helpers shared by Hue control and the orb interaction layer. */
final class HueColor {
    private HueColor() {}

    record XY(double x, double y) {}
    record Point(double x, double y) {}
    record Gamut(Point red, Point green, Point blue) {}

    // Common Hue gamut, used only when a device does not expose a gamut.
    static final Gamut DEFAULT_GAMUT = new Gamut(
        new Point(.675, .322), new Point(.409, .518), new Point(.167, .040));

    static XY rgbToXy(int rgb, Gamut gamut) {
        double r = linear((rgb >> 16) & 255), g = linear((rgb >> 8) & 255), b = linear(rgb & 255);
        double X = .664511*r + .154324*g + .162028*b;
        double Y = .283881*r + .668433*g + .047685*b;
        double Z = .000088*r + .072310*g + .986039*b;
        double sum = X + Y + Z;
        if (sum < 1e-9) return new XY(.3127, .3290);
        Point p = clip(new Point(X / sum, Y / sum), gamut == null ? DEFAULT_GAMUT : gamut);
        return new XY(p.x, p.y);
    }

    static int mixSrgb(int a, int b, double t) {
        t = clamp(t);
        int r = (int)Math.round(((a >> 16)&255)*(1-t) + ((b >> 16)&255)*t);
        int g = (int)Math.round(((a >> 8)&255)*(1-t) + ((b >> 8)&255)*t);
        int bl = (int)Math.round((a&255)*(1-t) + (b&255)*t);
        return (r<<16)|(g<<8)|bl;
    }

    static int mixLinearRgb(int a, int b, double t) {
        t = clamp(t);
        int r = encode(linear((a>>16)&255)*(1-t)+linear((b>>16)&255)*t);
        int g = encode(linear((a>>8)&255)*(1-t)+linear((b>>8)&255)*t);
        int bl = encode(linear(a&255)*(1-t)+linear(b&255)*t);
        return (r<<16)|(g<<8)|bl;
    }

    /** OKLab interpolation gives a smooth perceptual midpoint and supports recursive mixtures. */
    static int mixOklab(int a, int b, double t) {
        t = clamp(t);
        double[] x = toLab(a), y = toLab(b);
        for (int i=0;i<3;i++) x[i] = x[i]*(1-t)+y[i]*t;
        double l=x[0]+.3963377774*x[1]+.2158037573*x[2];
        double m=x[0]-.1055613458*x[1]-.0638541728*x[2];
        double s=x[0]-.0894841775*x[1]-1.2914855480*x[2];
        l=l*l*l; m=m*m*m; s=s*s*s;
        int r=encode(4.0767416621*l-3.3077115913*m+.2309699292*s);
        int g=encode(-1.2684380046*l+2.6097574011*m-.3413193965*s);
        int bl=encode(-.0041960863*l-.7034186147*m+1.7076147010*s);
        return (r<<16)|(g<<8)|bl;
    }

    private static double[] toLab(int rgb) {
        double r=linear((rgb>>16)&255), g=linear((rgb>>8)&255), b=linear(rgb&255);
        double l=Math.cbrt(.4122214708*r+.5363325363*g+.0514459929*b);
        double m=Math.cbrt(.2119034982*r+.6806995451*g+.1073969566*b);
        double s=Math.cbrt(.0883024619*r+.2817188376*g+.6299787005*b);
        return new double[]{.2104542553*l+.7936177850*m-.0040720468*s,
            1.9779984951*l-2.4285922050*m+.4505937099*s,
            .0259040371*l+.7827717662*m-.8086757660*s};
    }

    private static Point clip(Point p, Gamut g) {
        if (inside(p,g)) return p;
        Point white = new Point(.333333,.333333);
        Point closest = null; double best = Double.MAX_VALUE;
        Point[] v={g.red,g.green,g.blue};
        for(int i=0;i<3;i++) {
            Point q=project(p,v[i],v[(i+1)%3]);
            double d=dist2(p,q);
            if(d<best){best=d;closest=q;}
        }
        // Clipping follows the chromaticity ray from the white point to the device boundary.
        Point chosen=closest; best=Double.MAX_VALUE;
        for(int i=0;i<3;i++) {
            Point q=intersection(white,p,v[i],v[(i+1)%3]);
            if(q!=null){double d=dist2(p,q);if(d<best){best=d;chosen=q;}}
        }
        return chosen;
    }
    private static boolean inside(Point p,Gamut g) {
        double d1=cross(p,g.red,g.green),d2=cross(p,g.green,g.blue),d3=cross(p,g.blue,g.red);
        return (d1>=0&&d2>=0&&d3>=0)||(d1<=0&&d2<=0&&d3<=0);
    }
    private static double cross(Point p,Point a,Point b){return (p.x-b.x)*(a.y-b.y)-(a.x-b.x)*(p.y-b.y);}
    private static Point project(Point p,Point a,Point b){double dx=b.x-a.x,dy=b.y-a.y,t=clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy));return new Point(a.x+t*dx,a.y+t*dy);}
    private static Point intersection(Point a,Point b,Point c,Point d){double den=(b.x-a.x)*(d.y-c.y)-(b.y-a.y)*(d.x-c.x);if(Math.abs(den)<1e-9)return null;double t=((c.x-a.x)*(d.y-c.y)-(c.y-a.y)*(d.x-c.x))/den;double u=((c.x-a.x)*(b.y-a.y)-(c.y-a.y)*(b.x-a.x))/den;return t>=0&&u>=0&&u<=1?new Point(a.x+t*(b.x-a.x),a.y+t*(b.y-a.y)):null;}
    private static double dist2(Point a,Point b){return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y);}
    private static double linear(int c){double v=c/255.0;return v<=.04045?v/12.92:Math.pow((v+.055)/1.055,2.4);}
    private static int encode(double v){v=Math.max(0,Math.min(1,v));double s=v<=.0031308?12.92*v:1.055*Math.pow(v,1/2.4)-.055;return (int)Math.round(s*255);}
    private static double clamp(double t){return Math.max(0,Math.min(1,t));}
}
